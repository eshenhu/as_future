// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/context.h"
#include "as/detail/context_bind.h"
#include "as/detail/signal_core.h"
#include "as/promise.h"
#include "as/subscription.h"

#include <atomic>
#include <concepts>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace as {

namespace detail {

/** @brief A subscriber that a Signal with the arguments @p Args can start. Not part of the public API. */
template<typename... Args>
class Subscriber : public SubscriberBase
{
public:
    virtual void invoke(const Args&... args) = 0;
};

/** @brief A subscriber that runs the callable inline, on the notifying thread. Not part of the public API. */
template<typename Func, typename... Args>
class DirectSubscriber final : public Subscriber<Args...>
{
public:
    template<typename F>
    explicit DirectSubscriber(F&& f)
        : m_f(std::forward<F>(f))
    {}

    void invoke(const Args&... args) override
    {
        m_f(args...);
    }

private:
    std::decay_t<Func> m_f;
};

/**
 * @brief A subscriber that posts every notification to a context, as bindDeferred() does. Not part of the public API.
 *
 * The signal owns it, because no Subscription does. The wrapper releases the callable when the context stops.
 */
template<typename Func, typename... Args>
class ContextualSubscriber final : public Subscriber<Args...>
{
public:
    template<typename F>
    ContextualSubscriber(const Context& context, F&& f)
        : m_wrapper(context.bindDeferred(std::forward<F>(f)))
    {}

    explicit ContextualSubscriber(BindDeferredWrapper<std::decay_t<Func>> wrapper)
        : m_wrapper(std::move(wrapper))
    {}

    void invoke(const Args&... args) override
    {
        m_wrapper(args...);
    }

    [[nodiscard]] bool isDeferred() const noexcept override
    {
        return true;
    }

    [[nodiscard]] bool isObsolete() const noexcept override
    {
        return m_wrapper.isContextStopped();
    }

private:
    BindDeferredWrapper<std::decay_t<Func>> m_wrapper;
};

/** @brief What a next() future holds for the arguments @p Args: void, the value, or a tuple of two or more (AS-SG-011). */
template<typename... Args>
struct NextResult
{
    using Type = std::tuple<std::decay_t<Args>...>;
};

template<>
struct NextResult<>
{
    using Type = void;
};

template<typename Arg>
struct NextResult<Arg>
{
    using Type = std::decay_t<Arg>;
};

/**
 * @brief A subscriber that fulfills a promise with the first notification and then is obsolete. Not part of the public API.
 *
 * The signal owns it. If the signal is destroyed first, the promise dies unfulfilled and the future is broken (AS-SG-012).
 */
template<typename... Args>
class NextSubscriber final : public Subscriber<Args...>
{
public:
    using Result = typename NextResult<Args...>::Type;

    explicit NextSubscriber(Promise<Result> promise)
        : m_promise(std::move(promise))
    {}

    void invoke(const Args&... args) override
    {
        // Several threads may notify at once: only one fulfills the promise.
        if (m_isDelivered.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        if constexpr (sizeof...(Args) == 0) {
            m_promise.fulfill();
        } else if constexpr (sizeof...(Args) == 1) {
            m_promise.fulfill(args...);
        } else {
            m_promise.fulfill(Result{args...});
        }
        this->end();
    }

    [[nodiscard]] bool isObsolete() const noexcept override
    {
        return m_isDelivered.load(std::memory_order_acquire);
    }

private:
    Promise<Result> m_promise;
    std::atomic<bool> m_isDelivered{false};
};

} // namespace detail

/**
 * @brief A many-shot notifier that any number of subscribers attach to.
 *
 * Signal is a many-shot notifier: it can be notified many times. A signal with the arguments `Args...` passes them to
 * every subscriber as const lvalues. `Signal<>` has no arguments, and `Signal<const T&>` behaves as `Signal<T>`. In
 * contrast to a promise, which is fulfilled once, every notify() invokes the subscribers that are active at that moment.
 * This is not a POSIX signal. A POSIX signal is the operating-system mechanism.
 *
 * A synchronous subscriber, attached with subscribe(f), runs inline on the thread that calls notify(). The Subscription
 * that subscribe() returns keeps it alive.
 *
 * A notification works on a snapshot of the subscribers that it takes when it starts. A subscriber that is added during
 * a notification is not run by it, and one whose subscription ended before the snapshot is not run. No lock is held
 * while a subscriber runs, so a subscriber may subscribe, notify, end subscriptions and destroy the signal.
 *
 * @par Thread-safety
 * subscribe() and notify() may be called from any thread, also concurrently. Destroying the signal while another thread
 * is inside one of its member functions is a contract violation that is not detected. A subscriber of a synchronous
 * subscription must be safe to run on the notifying thread.
 *
 * @note notify() is `noexcept`: an exception that escapes a synchronous subscriber terminates the process. Keep
 *       subscribers `noexcept`.
 *
 * @code{.cpp}
 * as::Signal<int> volumeChanged;
 * as::Subscription subscription = volumeChanged.subscribe([](int volume) { show(volume); });
 * volumeChanged.notify(11); // show(11) runs here
 * @endcode
 *
 * @see Subscription
 */
template<typename T>
    requires std::copy_constructible<T> && std::equality_comparable<T>
class Attribute;

template<typename... Args>
class Signal
{
public:
    /** @brief Create a signal without subscribers. */
    Signal()
        : m_core(std::make_shared<detail::SignalCore>())
    {}

    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;
    Signal(Signal&&) = delete;
    Signal& operator=(Signal&&) = delete;

    /** @brief Destroy the signal. Subscriptions that are left stay valid and are inert. */
    ~Signal() = default;

    /**
     * @brief Subscribe to the signal with a synchronous subscriber.
     *
     * The subscriber runs inline, on the thread that calls notify(), for as long as the returned Subscription exists.
     * Ignoring the result ends the subscription at once.
     *
     * @param f The subscriber. It must be invocable with `const Args&...`, otherwise the call does not compile.
     * @return The token that keeps the subscription alive.
     */
    template<typename Func>
        requires std::invocable<std::decay_t<Func>&, const Args&...>
    [[nodiscard]] Subscription subscribe(Func&& f) const
    {
        auto subscriber = std::make_shared<detail::DirectSubscriber<Func, Args...>>(std::forward<Func>(f));
        m_core->bind(subscriber);
        return Subscription{std::move(subscriber)};
    }

    /**
     * @brief Subscribe to the signal with a contextual subscriber.
     *
     * Every notification posts @p f to the executor of @p context, also when notify() runs on that thread, and @p f gets
     * decayed copies of the arguments as lvalues. There is no token: the subscription lasts until the context stops or
     * the signal is destroyed. When the context stops or is reset, @p f is not run again and its captures are released
     * at once; the signal drops the entry at the next notify() or subscribe(). A notification that was already posted to
     * a live context is still delivered when the signal is destroyed. If @p f throws, the exception reaches the
     * executor's exception handler.
     *
     * @param context The context that runs @p f. It must outlive neither the call nor the signal; only its stop matters.
     * @param f The subscriber. It must be invocable with `const Args&...` and with lvalues of the decayed argument
     *          types, otherwise the call does not compile.
     */
    template<typename Func>
        requires detail::BindInvocable<std::decay_t<Func>, const Args&...>
    void subscribe(const Context& context, Func&& f) const
    {
        m_core->bindOwned(std::make_shared<detail::ContextualSubscriber<Func, Args...>>(context, std::forward<Func>(f)));
    }

    /**
     * @brief Get a future for the next notification.
     *
     * The future becomes ready with the arguments of the first notification that starts after this call: `void` for
     * `Signal<>`, `T` for `Signal<T>` and `std::tuple<Args...>` (decayed) for two or more. Earlier notifications are not
     * replayed. Several futures from next() become ready by the same notification, and each notification fulfills a future
     * only once. If the signal is destroyed first, the future is broken. A dropped future, or one without a continuation,
     * does not affect the signal.
     *
     * @return The future of the next notification.
     */
    [[nodiscard]] Future<typename detail::NextResult<Args...>::Type> next() const
    {
        Promise<typename detail::NextResult<Args...>::Type> promise;
        auto future = promise.future();
        m_core->bindOwned(std::make_shared<detail::NextSubscriber<Args...>>(std::move(promise)));
        return future;
    }

    /**
     * @brief Notify the signal: run every active subscriber with @p args, in subscription order.
     *
     * @param args The arguments, passed to every subscriber as const lvalues.
     *
     * @note This function is `noexcept`: an exception from a synchronous subscriber terminates the process.
     */
    void notify(const Args&... args) const noexcept
    {
        // Only locals are used after the snapshot, so that a subscriber may destroy this signal.
        auto subscribers = m_core->snapshot();
        for (auto& subscriber : subscribers) {
            if (subscriber->isActive()) {
                static_cast<detail::Subscriber<Args...>&>(*subscriber).invoke(args...);
            }
            subscriber.reset();
        }
    }

private:
    template<typename T>
        requires std::copy_constructible<T> && std::equality_comparable<T>
    friend class Attribute;

    using Snapshot = std::vector<std::shared_ptr<detail::SubscriberBase>>;

    /**
     * @brief Subscribe an already bound wrapper as a contextual subscriber. Used by Attribute, which binds the callable
     *        once for the replay and for the changes.
     */
    template<typename F>
    void subscribeBound(detail::BindDeferredWrapper<F> wrapper) const
    {
        m_core->bindOwned(std::make_shared<detail::ContextualSubscriber<F, Args...>>(std::move(wrapper)));
    }

    /**
     * @brief First half of a notification: take the snapshot and run the contextual subscribers, which only post.
     *
     * The caller may hold a lock, because no user code runs. Finish with finishNotify() after releasing it.
     */
    [[nodiscard]] Snapshot notifyDeferred(const Args&... args) const
    {
        auto subscribers = m_core->snapshot();
        for (auto& subscriber : subscribers) {
            if (subscriber->isDeferred()) {
                if (subscriber->isActive()) {
                    static_cast<detail::Subscriber<Args...>&>(*subscriber).invoke(args...);
                }
                subscriber.reset();
            }
        }
        return subscribers;
    }

    /** @brief Second half of a notification: run the synchronous subscribers that notifyDeferred() left in @p subscribers. */
    static void finishNotify(Snapshot& subscribers, const Args&... args) noexcept
    {
        for (auto& subscriber : subscribers) {
            if (subscriber) {
                if (subscriber->isActive()) {
                    static_cast<detail::Subscriber<Args...>&>(*subscriber).invoke(args...);
                }
                subscriber.reset();
            }
        }
    }

    std::shared_ptr<detail::SignalCore> m_core;
};

} // namespace as
