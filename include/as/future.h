// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"
#include "as/context.h"
#include "as/detail/shared_state.h"
#include "as/expected.h"

#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

namespace as {

template<typename T>
class Future;

template<typename T>
class Promise;

namespace detail {

/** @brief The value a continuation of a @c Future<T> receives: @p T, or @c U for a nested @c Future<Future<U>> (AS-FP-018). */
template<typename T>
struct ThenValueOf
{
    using Type = T;
};

template<typename U>
struct ThenValueOf<Future<U>>
{
    using Type = U;
};

template<typename T>
using ThenValue = typename ThenValueOf<T>::Type;

/** @brief Whether @p T is a @c Future<U>, so that a @c Future<T> is nested. */
template<typename T>
inline constexpr bool isFuture = false;

template<typename U>
inline constexpr bool isFuture<Future<U>> = true;

/**
 * @brief What a continuation of a @c Future<T> may be, and what it returns.
 *
 * @c isValid is true when @p F is invocable with the value of the future (with no argument for @c void). For a nested
 * @c Future<Future<U>> that value is the @c U of the inner future. @c Result is the type it returns, and @c void when
 * @p F is not valid, so a failed constraint is the only error.
 */
template<typename T, typename F>
struct ContinuationTraits
{
    static constexpr bool isValid = false;
    using Result = void;
};

template<typename T, typename F>
    requires(!std::is_void_v<ThenValue<T>> && std::is_invocable_v<F&, ThenValue<T>>)
struct ContinuationTraits<T, F>
{
    static constexpr bool isValid = true;
    using Result = std::invoke_result_t<F&, ThenValue<T>>;
};

template<typename T, typename F>
    requires(std::is_void_v<ThenValue<T>> && std::is_invocable_v<F&>)
struct ContinuationTraits<T, F>
{
    static constexpr bool isValid = true;
    using Result = std::invoke_result_t<F&>;
};

/** @brief Whether @p R is a @c Future<Expected<U, E>> with the error type @p E. */
template<typename R, typename E>
inline constexpr bool isFutureOfExpectedWithError = false;

template<typename V, typename E>
inline constexpr bool isFutureOfExpectedWithError<Future<Expected<V, E>>, E> = true;

/** @brief The @c Expected<U, E> that a whenOk() continuation produces: @p R itself, or the result of a @c Future<R>. */
template<typename R>
struct WhenOkOutcome
{
    using Type = R;
};

template<typename R>
struct WhenOkOutcome<Future<R>>
{
    using Type = R;
};

/**
 * @brief What a whenOk() continuation of a future of @p Outcome may be, and what it returns (AS-WO-004, AS-WO-005).
 *
 * @p Outcome must be an @c Expected<V, E>. @c F is invoked with the @c V (no argument for @c void) and must return an
 * @c Expected<U, E> or a @c Future<Expected<U, E>> with the same @c E. @c Result is that return type.
 */
template<typename Outcome, typename F>
struct WhenOkTraits
{
    static constexpr bool isValid = false;
    using Result = void;
};

template<typename V, typename E, typename F>
    requires(!std::is_void_v<V> && std::is_invocable_v<F&, V>)
struct WhenOkTraits<Expected<V, E>, F>
{
    using Result = std::invoke_result_t<F&, V>;
    static constexpr bool isValid = isExpectedWithError<Result, E> || isFutureOfExpectedWithError<Result, E>;
};

template<typename E, typename F>
    requires std::is_invocable_v<F&>
struct WhenOkTraits<Expected<void, E>, F>
{
    using Result = std::invoke_result_t<F&>;
    static constexpr bool isValid = isExpectedWithError<Result, E> || isFutureOfExpectedWithError<Result, E>;
};

/** @brief A callable that @c Future<Expected<V, E>>::whenOk() accepts, also for a nested future (AS-WO-004, AS-WO-007). */
template<typename Outcome, typename F>
concept WhenOkCallable = WhenOkTraits<Outcome, std::decay_t<F>>::isValid;

/** @brief A callable that @c Future<T>::then() accepts (AS-FP-010). */
template<typename T, typename F>
concept ThenCallable = ContinuationTraits<T, std::decay_t<F>>::isValid;

/** @brief A callable that @c Future<T>::map() accepts: a continuation that is @c noexcept (AS-FP-022). Not for nested futures. */
template<typename T, typename F>
concept MapCallable =
    !isFuture<T> && ThenCallable<T, F> &&
    (std::is_void_v<T> ? std::is_nothrow_invocable_v<std::decay_t<F>&> : std::is_nothrow_invocable_v<std::decay_t<F>&, T>);

/** @brief Gives the library and its tests the shared state of a Future. Not part of the public API. */
struct FutureAccess
{
    template<typename T>
    [[nodiscard]] static const std::shared_ptr<SharedState<T>>& state(const Future<T>& future) noexcept
    {
        return future.m_state;
    }
};

} // namespace detail

/**
 * @brief The consumer-side handle to a result that may not exist yet.
 *
 * When a promise is fulfilled, a future becomes ready. At most one continuation can be attached, with then(), map() or
 * whenOk(). Because a broken future never runs its continuation, attaching one after the last promise was destroyed
 * unfulfilled, or after the continuation producing it was cancelled, releases that callable without invoking it. Unlike
 * @c std::future, there is no blocking get or wait, and no @c waitFor() or @c cancel(). Expected failures are values
 * (@c as::Expected), not exceptions.
 *
 * A Future is a copyable handle: all copies refer to one shared one-shot state. A future is created ready by implicit
 * conversion from its value, @c as::Future<int> @c f @c = @c 42, and a @c Future<void>{} is ready. A nested future's
 * continuation receives the inner value once both futures are ready, and unwrap() flattens it.
 *
 * Using a moved-from Future for anything but assignment or destruction is a contract violation.
 *
 * @par Thread-safety
 * Futures and promises are thread-safe as long as no contract is violated: any thread can fulfill a promise or attach a
 * continuation, and the continuation receives the value exactly once.
 *
 * @code{.cpp}
 * as::Future<int> answer()
 * {
 *     return 42; // an already ready future
 * }
 * @endcode
 *
 * @tparam T The result type, or @c void.
 * @see Promise
 */
template<typename T>
class Future
{
public:
    /**
     * @brief Create a ready @c Future<void>.
     *
     * This constructor is only available for @c Future<void>. Its state holds no value, and continuations attached to it run
     * like those of any other ready future (AS-FP-008).
     */
    Future()
        requires(std::is_void_v<T>)
        : m_state{std::make_shared<detail::SharedState<T>>(std::monostate{})}
    {}

    /**
     * @brief Create a future that is already ready with @p value.
     *
     * This is an implicit conversion, so a function that returns a Future can return its result directly.
     *
     * @param value The result.
     */
    template<typename U = T>
        requires(!std::is_void_v<U>)
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): a ready future is spelled `Future<int> f = 42;`.
    Future(std::type_identity_t<U> value)
        : m_state{std::make_shared<detail::SharedState<T>>(std::move(value))}
    {}

    /**
     * @brief Create a ready future of an @c Expected from anything that converts to it.
     *
     * With this, @c as::FutureExpected<int> @c f @c = @c 42 holds the value 42, and @c as::Unexpected{error} gives a ready
     * future that holds the error (AS-WO-001).
     *
     * @param value A value or an @c Unexpected that @c Expected<V, E> can be constructed from.
     */
    template<typename V>
        requires(detail::isExpected<T> && !std::same_as<std::remove_cvref_t<V>, T> && !detail::isFuture<std::remove_cvref_t<V>> &&
                 std::constructible_from<T, V>)
    // NOLINTNEXTLINE(google-explicit-constructor, bugprone-forwarding-reference-overload): `FutureExpected<int> f = 42;`.
    Future(V&& value)
        : Future(T(std::forward<V>(value)))
    {}

    Future(const Future&) = default;
    Future& operator=(const Future&) = default;
    Future(Future&&) noexcept = default;
    Future& operator=(Future&&) noexcept = default;
    ~Future() = default;

    /**
     * @brief Run @p f with the result, on the executor thread of @p context.
     *
     * @p f runs exactly once and never inline: not from then() when the future is already ready, and not from the
     * fulfilling thread. The order of then() and fulfill() does not matter. The value is moved into @p f, so a move-only
     * result works. For a @c Future<void>, @p f takes no argument.
     *
     * A future has at most one continuation; a second then() or map() on the same state is a contract violation. If the
     * promise dies unfulfilled, the context stops first, or @p f throws, @p f is not invoked (or does not finish), its
     * captures are released, and the returned future is broken: continuations attached to it never run. A throwing
     * @p f also reaches the exception handler of the executor.
     *
     * Destroying every handle of this future does not cancel the continuation.
     *
     * On a nested @c Future<Future<U>>, @p f receives the @c U of the inner future (no argument for @c Future<Future<void>>),
     * not the inner future. It runs after both futures are ready, with a single hop through @p context (AS-FP-018). If either
     * future is broken, @p f is not invoked and the returned future is broken. Use unwrap() to get the inner
     * @c Future<U> itself.
     *
     * @param context The context whose executor runs @p f. Stopping the context (destroying it) discards the continuation.
     * @param f The continuation. Invocable with the value (by value, @c const @c T& or @c T&&), or with no argument for
     *        @c void. For a nested future the value is the inner @c U.
     * @return A future of the result of @p f: @c Future<void> for @c void, @c Future<Future<U>> when @p f returns a
     *         @c Future<U>.
     */
    template<typename F>
        requires detail::ThenCallable<T, F>
    Future<typename detail::ContinuationTraits<T, std::decay_t<F>>::Result> then(const Context& context, F&& f) const;

    /**
     * @brief Run @p f inline with the result, on the fulfilling thread.
     *
     * map runs on the fulfilling thread: the thread that fulfills the upstream promise, with no context. If the future is
     * already ready, @p f runs inline in map(), on the calling thread, before it returns. A map() after
     * a then() therefore runs on the executor thread of the context of that then(). @p f must be @c noexcept, trivial and
     * non-blocking; use then() when the thread matters. A callable that is not @c noexcept does not compile.
     *
     * A future has at most one continuation; a second then() or map() on the same state is a contract violation. If the
     * promise dies unfulfilled, @p f is not invoked and its captures are destroyed on the thread that breaks the chain,
     * so they must not depend on a thread. There is no context, so nothing else cancels a map().
     *
     * @note map() is not available on a nested @c Future<Future<U>>, because an inline continuation cannot wait for the inner
     *       future. Use then() or unwrap().
     *
     * @param f The continuation. Invocable with the value, or with no argument for @c void.
     * @return A future of the result of @p f.
     */
    template<typename F>
        requires detail::MapCallable<T, F>
    Future<typename detail::ContinuationTraits<T, std::decay_t<F>>::Result> map(F&& f) const;

    /**
     * @brief Run @p f with the value only when this future holds a value, on the executor thread of @p context.
     *
     * This is then() for a future of @c Expected<V, E>: @p f takes the @c V (no argument for @c Expected<void, E>). When the
     * future holds an error, @p f is not invoked and the error is forwarded unchanged to the returned future
     * (AS-WO-003). @p f returns an @c Expected<U, E> or a @c Future<Expected<U, E>> with the same @c E, anything else
     * does not compile (AS-WO-004). The result is a @c Future<Expected<U, E>>, or a @c Future<Future<Expected<U, E>>> when
     * @p f returns a future (AS-WO-005).
     *
     * On a nested @c Future<Future<Expected<V, E>>> the inner future is awaited first (AS-WO-006). whenOk() exists only for
     * futures of @c Expected (AS-WO-007). It is a continuation: it never runs inline, and a second continuation on the
     * same state is a contract violation (AS-WO-008). All other rules of then() apply.
     *
     * @param context The context whose executor runs @p f.
     * @param f The continuation. It runs only when the future holds a value.
     * @return A future of the result of @p f, or of the forwarded error.
     */
    template<typename F>
        requires detail::WhenOkCallable<detail::ThenValue<T>, F>
    Future<typename detail::WhenOkTraits<detail::ThenValue<T>, std::decay_t<F>>::Result> whenOk(const Context& context, F&& f) const;

    /**
     * @brief Flatten a @c Future<Future<U>> into a @c Future<U>.
     *
     * The result becomes ready after the inner future is ready, by hopping through @p context: the same as
     * @c then(context, identity), so it is never inline and stopping the context breaks the result (AS-FP-019). Only a
     * nested future has unwrap(). It is a continuation, so a second continuation on the same state is a contract
     * violation.
     *
     * @param context The context whose executor completes the result.
     * @return A future of the inner result.
     */
    [[nodiscard]] Future<detail::ThenValue<T>> unwrap(const Context& context) const
        requires detail::isFuture<T>;

private:
    friend class Promise<T>;
    friend struct detail::FutureAccess;

    explicit Future(std::shared_ptr<detail::SharedState<T>> state) noexcept
        : m_state{std::move(state)}
    {}

    [[nodiscard]] const std::shared_ptr<detail::SharedState<T>>& state() const
    {
        assertThat(m_state != nullptr, "Future used after it was moved from");
        return m_state;
    }

    std::shared_ptr<detail::SharedState<T>> m_state;
};

/** @brief A future of an @c Expected<T, E>, with @c as::Failure as the default error (AS-WO-001). */
template<typename T, typename E = Failure>
using FutureExpected = Future<Expected<T, E>>;

/** @brief A promise of an @c Expected<T, E>, with @c as::Failure as the default error (AS-WO-001). */
template<typename T, typename E = Failure>
using PromisedExpected = Promise<Expected<T, E>>;

} // namespace as

// Promise needs the complete Future, and then() needs the complete Promise when it is instantiated: both come last.
#include "as/detail/context_bind.h"         // IWYU pragma: keep
#include "as/detail/future_continuations.h" // IWYU pragma: keep
#include "as/promise.h"                     // IWYU pragma: keep
