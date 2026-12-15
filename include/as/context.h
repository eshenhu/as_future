// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/context_state.h"
#include "as/executor.h"

#include <concepts>
#include <memory>
#include <type_traits>

namespace as {

class Context;

namespace detail {

/** @brief What Context::bind() returns. Defined in as/detail/context_bind.h, which as/future.h includes. */
template<typename F>
class BindWrapper;

/** @brief What Context::bindDeferred() returns. Defined in as/detail/context_bind.h, which as/future.h includes. */
template<typename F>
class BindDeferredWrapper;

/** @brief Gives the future machinery the state of a Context. Not part of the public API. */
struct ContextAccess
{
    [[nodiscard]] static const std::shared_ptr<ContextState>& state(const Context& context) noexcept;
};

} // namespace detail

/**
 * @brief The single-owner object that defines the lifetime of bound work and the executor it runs on.
 *
 * A Context is neither copyable nor movable, and is normally a class member. It is bound to one executor. Everything
 * bound to the context (a posted task, a bind() wrapper, a continuation attached with Future::then()) runs on that
 * executor's thread. Destroying the context or calling reset() stops it: pending work is not invoked, its captures are
 * released on the thread that stops the context, and the stop handlers registered with onStop() run once.
 *
 * Use bind() when a callable may be invoked from any thread: it runs inline on the executor's thread and is posted from
 * any other. Use bindDeferred() to always post. Use onStop() for a stop handler, which cannot be unregistered.
 *
 * @par Thread-safety
 * Use a context from one thread at a time. The executor it is bound to is single-threaded,
 * and post() may be called from any thread, as for every Executor. Wrappers from bind() and bindDeferred() may be copied
 * and called from any thread.
 *
 * @warning The destructor and reset() must run on the executor's thread while the executor runs, and never from a
 *          callable of the same context, or the process aborts (see ~Context()).
 *
 * @code{.cpp}
 * class Service
 * {
 * public:
 *     void start()
 *     {
 *         m_context.post([this] { m_started = true; }); // never runs after ~Service()
 *     }
 *
 * private:
 *     bool m_started = false;
 *     as::Context m_context; // declared last, so it is destroyed first
 * };
 * @endcode
 *
 * @see Future::then(), Executor
 */
class Context
{
public:
    /**
     * @brief Bind to the executor of the calling thread, Executor::thisThread().
     *
     * The executor is fetched once, here. A context created on a thread that has no executor creates one, with the
     * runtime's factory (see Executor::thisThread()).
     */
    Context();

    /**
     * @brief Bind to @p executor.
     *
     * The context keeps the executor alive for as long as anything bound to the context is pending. Passing a null
     * executor is a contract violation, and aborts before the context is created.
     *
     * @param executor The executor that runs everything bound to this context.
     */
    explicit Context(std::shared_ptr<Executor> executor);

    /**
     * @brief Stop the context: pending bound work does not run, and its captures are released.
     *
     * Every pending continuation and posted task that has not run yet is discarded, and its captures are released at
     * this call, on the calling thread. The executor itself is not stopped or destroyed.
     *
     * @warning While the executor runs, this must be called on the executor's thread, or the process aborts. It also
     *          aborts when called from a callable of this context (a task, a bind() wrapper, a continuation, an onStop()
     *          handler). Destroy the context after the executor stopped, or from a task of a different context.
     */
    ~Context();

    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    Context(Context&&) = delete;
    Context& operator=(Context&&) = delete;

    /**
     * @brief Get the executor the context is bound to.
     *
     * The executor is the same object for the whole life of the context. The reference is valid as long as the
     * context is.
     *
     * @return The executor.
     */
    [[nodiscard]] const std::shared_ptr<Executor>& executor() const noexcept;

    /**
     * @brief Check whether the caller runs on the executor's thread.
     *
     * This method does not change the context. It is the same check as `executor()->isThisThread()`.
     *
     * @return What `executor()->isThisThread()` returns.
     */
    [[nodiscard]] bool isThisThread() const noexcept;

    /**
     * @brief Post a task to the executor.
     *
     * The task never runs inline, and tasks run in the order posted. If the context stops before the task ran, the task
     * is not invoked and its captures are released at the stop.
     *
     * @param task The task to run.
     */
    void post(Executor::Task task) const;

    /**
     * @brief Post a task to the executor, to run after a delay.
     *
     * This method behaves like post(Executor::Task) and follows the delay rules of Executor::post(Executor::Delay,
     * Executor::Task): a negative delay counts as zero. If the context stops before the task ran, the task is not
     * invoked and its captures are released at the stop, although the executor keeps an empty entry until the due time.
     *
     * @param delay How long to wait before the task becomes due.
     * @param task The task to run.
     */
    void post(Executor::Delay delay, Executor::Task task) const;

    /**
     * @brief Stop the context and start a fresh one on the same executor.
     *
     * This is equivalent to destroying the context and creating a new one bound to the same executor. The new state is
     * installed first, and the old one is stopped afterwards, on the calling thread: everything that was bound to the
     * context and has not run yet (tasks, delayed tasks, continuations) is discarded, and its captures are released
     * before this method returns. Work that a releasing destructor posts to the context belongs to the new state and runs
     * normally, and so does everything bound after this call. Wrappers obtained before the call stay bound to the old
     * state and do nothing.
     *
     * @note This function is not thread-safe: while it executes, no other member function of the same context may be
     *       called.
     *
     * @warning While the executor runs, this must be called on the executor's thread, or the process aborts. It also
     *          aborts when called from a callable of this context, including an onStop() handler. Resetting a different
     *          context from a callable is allowed.
     */
    void reset();

    /**
     * @brief Register @p f to run when the context is reset or destroyed.
     *
     * The context keeps @p f. It runs once, on the thread that calls reset() or destroys the context, after everything
     * bound to the context was released, and in the order the handlers were registered. @p f and its captures are
     * released right after it ran. A handler belongs to the generation of the context at the time of this call: after
     * reset() it has already run, and a handler registered then belongs to the new generation. Work that @p f registers
     * on the context (a post, another onStop()) lands in the new generation and runs normally. @p f must not reset or
     * destroy this context (AS-CX-026).
     *
     * A handler cannot be unregistered, and its captures live until the context stops. Capture only what outlives the
     * context, or a @c std::weak_ptr. This is the only public cancellation hook.
     *
     * @note This function is not thread-safe. Call it from one thread at a time, as for the rest of the context.
     *
     * @code{.cpp}
     * m_context.onStop([this] { m_request.cancel(); });
     * @endcode
     *
     * @param f The handler.
     */
    void onStop(Executor::Task f);

    /**
     * @brief Bind @p f to this context, to hand it to an API that invokes it from any thread.
     *
     * The returned wrapper takes the arguments of @p f. Called on the executor's thread it runs @p f inline, and the
     * returned future is ready with the result. Called from any other thread it posts @p f, and the future becomes ready
     * after @p f ran. The future holds a @c std::optional of the result (a @c std::monostate for @c void), and a
     * @c Future<U> returned by @p f is flattened to a @c std::optional<U>. Once the context stopped, the wrapper does
     * nothing and returns a future that is ready with @c std::nullopt.
     *
     * The wrapper is copyable, can be called any number of times from any thread, and all copies share one callable.
     * When the context stops, @p f and its captures are destroyed at once, even when calls are still queued; destroying
     * every copy of the wrapper does not cancel a queued call. A wrapper keeps its generation: after reset() it stays a
     * no-op. On the posted path the wrapper stores a decayed copy of each argument and passes it to @p f as an lvalue.
     * If @p f throws, the exception reaches the caller (inline) or the executor's exception handler (posted).
     *
     * @note This function is defined in as/future.h, because it returns futures. Include that header to use it.
     *
     * @code{.cpp}
     * externalApi.getDataAsync(m_context.bind([this](int data) { m_data = data; }));
     * @endcode
     *
     * @param f The callable. It must be invocable with the arguments of every call, also as lvalues of the decayed types.
     * @return The wrapper.
     */
    template<typename F>
        requires std::constructible_from<std::decay_t<F>, F>
    [[nodiscard]] detail::BindWrapper<std::decay_t<F>> bind(F&& f) const;

    /**
     * @brief Bind @p f to this context, so that every call is posted to the executor.
     *
     * The returned wrapper takes the arguments of @p f and returns nothing. Unlike the wrapper of bind() it never runs
     * @p f inline, also when it is called on the executor's thread, so a call never re-enters the caller's code. Once the
     * context stopped, the wrapper does nothing. In all other respects it behaves like the wrapper of bind(): it is
     * copyable, callable any number of times from any thread, all copies share one callable, a stop destroys @p f and its
     * captures at once even when calls are queued, destroying every copy does not cancel a queued call, and @p f receives
     * decayed copies of the arguments as lvalues. If @p f throws, the exception reaches the executor's exception handler.
     *
     * @note This function is defined in as/future.h, like bind(). Include that header to use it.
     *
     * @code{.cpp}
     * auto handleEvent = m_context.bindDeferred([this](int data) { m_lastEvent = data; });
     * handleEvent(7); // runs after the current task, never inside this call
     * @endcode
     *
     * @param f The callable. It must be invocable with the arguments of every call, as lvalues of the decayed types.
     * @return The wrapper.
     */
    template<typename F>
        requires std::constructible_from<std::decay_t<F>, F>
    [[nodiscard]] detail::BindDeferredWrapper<std::decay_t<F>> bindDeferred(F&& f) const;

private:
    friend struct detail::ContextAccess;

    std::shared_ptr<detail::ContextState> m_state;
};

inline const std::shared_ptr<detail::ContextState>& detail::ContextAccess::state(const Context& context) noexcept
{
    return context.m_state;
}

} // namespace as
