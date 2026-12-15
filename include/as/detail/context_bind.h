// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/context.h"
#include "as/detail/context_state.h"
#include "as/detail/shared_state.h"

#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace as {

template<typename T>
class Future;

template<typename T>
class Promise;

} // namespace as

namespace as::detail {

/** @brief The value that a bound call of result type @p R delivers inside the @c std::optional (AS-CX-011). */
template<typename R>
struct BindValue
{
    using Type = R;
};

template<>
struct BindValue<void>
{
    using Type = std::monostate;
};

/** @brief A future that @p f returns is flattened: the wrapper delivers the value of the inner future. */
template<typename U>
struct BindValue<Future<U>>
{
    using Type = StoredValue<U>;
};

/** @brief The @c std::optional that the future of a bound call of result type @p R holds. */
template<typename R>
using BindOptional = std::optional<typename BindValue<std::remove_cvref_t<R>>::Type>;

/** @brief The result of calling @p F with the arguments @p Args, as the future of the wrapper holds it. */
template<typename F, typename... Args>
using BindResultOf = Future<BindOptional<std::invoke_result_t<F&, Args...>>>;

/**
 * @brief Whether a wrapper of @p F can be called with @p Args: inline with the arguments forwarded, and posted with
 *        lvalues of the decayed argument types (AS-CX-031).
 */
template<typename F, typename... Args>
concept BindInvocable = std::is_invocable_v<F&, Args...> && std::is_invocable_v<F&, std::decay_t<Args>&...> &&
                        std::is_same_v<std::invoke_result_t<F&, Args...>, std::invoke_result_t<F&, std::decay_t<Args>&...>>;

/** @brief Whether @p R is a @c Future<U>. */
template<typename R>
inline constexpr bool isBoundFuture = false;

template<typename U>
inline constexpr bool isBoundFuture<Future<U>> = true;

/**
 * @brief Fulfill @p promise when @p inner is ready, with the value of @p inner.
 *
 * The continuation owns a copy of the promise. If @p inner breaks, the continuation is destroyed and with it the promise,
 * so the future of the wrapper is broken (AS-CX-011).
 */
template<typename Opt, typename U>
void fulfillFromFuture(const Promise<Opt>& promise, const Future<U>& inner)
{
    if constexpr (std::is_void_v<U>) {
        std::ignore = inner.map([promise]() noexcept { promise.fulfill(Opt{std::monostate{}}); });
    } else {
        std::ignore = inner.map([promise](U value) noexcept { promise.fulfill(Opt{std::move(value)}); });
    }
}

/**
 * @brief Fulfill @p promise with the result of @p invoke, in the form that AS-CX-011 describes.
 *
 * @tparam R The result type of the bound callable.
 * @param promise The promise of the wrapper's future.
 * @param invoke Calls the bound callable.
 */
template<typename R, typename Opt, typename Invoke>
void fulfillFromCall(const Promise<Opt>& promise, Invoke&& invoke)
{
    if constexpr (std::is_void_v<R>) {
        invoke();
        promise.fulfill(Opt{std::monostate{}});
    } else if constexpr (isBoundFuture<std::remove_cvref_t<R>>) {
        fulfillFromFuture(promise, invoke());
    } else {
        promise.fulfill(Opt{invoke()});
    }
}

/**
 * @brief The callable of a bind() or bindDeferred() wrapper, shared by all copies of the wrapper and by every queued call.
 *
 * The callable lives in a slot that the stop of the context empties, so a stop releases its captures at once. Whoever holds
 * the shared pointer (a wrapper copy, or a queued call) keeps the slot alive, but not the callable (AS-CX-015, AS-CX-017).
 *
 * @tparam F The type of the callable.
 */
template<typename F>
struct SharedCallable
{
    /**
     * @brief Create the slot and register its stop callback.
     *
     * @param contextState The state of the context the callable is bound to.
     * @param callable The callable to keep.
     */
    SharedCallable(std::shared_ptr<ContextState> contextState, F callable)
        : context{std::move(contextState)}
        , slot{*context, std::move(callable)}
    {}

    std::shared_ptr<ContextState> context;
    StopSlot<F> slot;
};

/**
 * @brief What Context::bind() returns: a copyable wrapper around a callable that is shared with all its copies.
 *
 * The callable lives in one slot that the stop of the context empties, so a stop releases its captures at once. Calls that
 * are queued keep the shared state alive, and so the destruction of every wrapper copy does not cancel them (AS-CX-017).
 *
 * @tparam F The type of the bound callable.
 */
template<typename F>
class BindWrapper
{
public:
    /**
     * @brief Create a wrapper around @p callable.
     *
     * @param context The state of the context the wrapper is bound to.
     * @param callable The callable to bind.
     */
    BindWrapper(std::shared_ptr<ContextState> context, F callable)
        : m_shared{std::make_shared<SharedCallable<F>>(std::move(context), std::move(callable))}
    {}

    /**
     * @brief Call the bound callable: inline on the executor thread, posted from any other thread.
     *
     * @param args The arguments of the call.
     * @return A future of an @c std::optional of the result, which holds @c std::nullopt when the context stopped.
     */
    template<typename... Args>
        requires BindInvocable<F, Args...>
    BindResultOf<F, Args...> operator()(Args&&... args) const;

private:
    std::shared_ptr<SharedCallable<F>> m_shared;
};

template<typename F>
template<typename... Args>
    requires BindInvocable<F, Args...>
BindResultOf<F, Args...> BindWrapper<F>::operator()(Args&&... args) const
{
    using R = std::invoke_result_t<F&, Args...>;
    using Opt = BindOptional<R>;
    Promise<Opt> promise;
    auto future = promise.future();
    SharedCallable<F>& shared = *m_shared;
    if (shared.context->stopToken().stop_requested()) {
        promise.fulfill(Opt{std::nullopt});
        return future;
    }
    if (shared.context->executor()->isThisThread()) {
        F* callable = shared.slot.get();
        if (callable == nullptr) {
            promise.fulfill(Opt{std::nullopt});
            return future;
        }
        const ContextState::CallbackScope scope{shared.slot.callbackDepth()};
        fulfillFromCall<R>(promise, [&] { return std::invoke(*callable, std::forward<Args>(args)...); });
        return future;
    }
    shared.context->executor()->post(
        [shared = m_shared, stored = std::tuple<std::decay_t<Args>...>{std::forward<Args>(args)...}, promise]() mutable {
            F* callable = shared->slot.get();
            if (callable == nullptr) {
                promise.fulfill(Opt{std::nullopt});
                return;
            }
            const ContextState::CallbackScope scope{shared->slot.callbackDepth()};
            fulfillFromCall<R>(promise, [&] { return std::apply(*callable, stored); });
        });
    return future;
}

/**
 * @brief What Context::bindDeferred() returns: a copyable wrapper that always posts the call (AS-CX-018, AS-CX-019).
 *
 * It shares the callable model of BindWrapper, but returns nothing and never runs the callable inline.
 *
 * @tparam F The type of the bound callable.
 */
template<typename F>
class BindDeferredWrapper
{
public:
    /**
     * @brief Create a wrapper around @p callable.
     *
     * @param context The state of the context the wrapper is bound to.
     * @param callable The callable to bind.
     */
    BindDeferredWrapper(std::shared_ptr<ContextState> context, F callable)
        : m_shared{std::make_shared<SharedCallable<F>>(std::move(context), std::move(callable))}
    {}

    /**
     * @brief Post a call of the bound callable to the executor, also when called on the executor's thread.
     *
     * @param args The arguments of the call. The callable receives decayed copies of them, as lvalues.
     */
    template<typename... Args>
        requires BindInvocable<F, Args...>
    void operator()(Args&&... args) const
    {
        if (m_shared->context->stopToken().stop_requested()) {
            return;
        }
        m_shared->context->executor()->post(
            [shared = m_shared, stored = std::tuple<std::decay_t<Args>...>{std::forward<Args>(args)...}]() mutable {
                if (F* callable = shared->slot.get()) {
                    const ContextState::CallbackScope scope{shared->slot.callbackDepth()};
                    std::apply(*callable, stored);
                }
            });
    }

    /** @brief Whether the context stopped. Used by Signal to drop the entry of a contextual subscriber (AS-SG-010). */
    [[nodiscard]] bool isContextStopped() const noexcept
    {
        return m_shared->context->stopToken().stop_requested();
    }

private:
    std::shared_ptr<SharedCallable<F>> m_shared;
};

} // namespace as::detail

namespace as {

template<typename F>
    requires std::constructible_from<std::decay_t<F>, F>
detail::BindWrapper<std::decay_t<F>> Context::bind(F&& f) const
{
    return detail::BindWrapper<std::decay_t<F>>{m_state, std::forward<F>(f)};
}

template<typename F>
    requires std::constructible_from<std::decay_t<F>, F>
detail::BindDeferredWrapper<std::decay_t<F>> Context::bindDeferred(F&& f) const
{
    return detail::BindDeferredWrapper<std::decay_t<F>>{m_state, std::forward<F>(f)};
}

} // namespace as
