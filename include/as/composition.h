// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/context.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/thread.h"

#include <chrono>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace as::detail {

/**
 * @brief What the result type of a composition input may be: anything but a nested future (AS-CM-016).
 *
 * A composition input is a @c Future<T> rvalue with such a @p T. whenAll(), whenAny() and expiresIn() share this one rule.
 */
template<typename T>
concept CompositionResult = !isFuture<T>;

/**
 * @brief The state that all inner continuations of one whenAll() share (AS-CM-001, AS-CM-003).
 *
 * Only the inner continuations own it. They all run on the executor thread of one context, so the slots and the counter
 * need no atomics (AS-CM-007). The last continuation to deliver fulfills the output. When the last continuation is
 * released without that (an input is broken, or the context stopped), the state dies and so does the output promise
 * unfulfilled, which breaks the result (AS-CM-003).
 *
 * @tparam Ts The result types of the inputs, @c void included.
 */
template<typename... Ts>
class WhenAllState
{
public:
    using Result = std::tuple<StoredValue<Ts>...>;

    /** @brief The future of the combined result. Call once, before the first deliver(). */
    [[nodiscard]] Future<Result> future()
    {
        return m_output.future();
    }

    /**
     * @brief Store the result of input @p I, and fulfill the output when it was the last one.
     *
     * @tparam I The index of the input.
     */
    template<std::size_t I, typename Value>
    void deliver(Value&& value)
    {
        std::get<I>(m_slots).emplace(std::forward<Value>(value));
        ++m_delivered;
        if (m_delivered == sizeof...(Ts)) {
            fulfill(std::index_sequence_for<Ts...>{});
        }
    }

private:
    template<std::size_t... Is>
    void fulfill(std::index_sequence<Is...> /*indices*/)
    {
        m_output.fulfill(Result{std::move(*std::get<Is>(m_slots))...});
    }

    Promise<Result> m_output;
    std::tuple<std::optional<StoredValue<Ts>>...> m_slots;
    std::size_t m_delivered = 0;
};

/**
 * @brief The state that all inner continuations of one whenAny() share (AS-CM-005, AS-CM-007, AS-CM-017).
 *
 * Only the inner continuations own it, and they all run on the executor thread of one context, so the optional promise
 * needs no atomics: the first delivery fulfills it and empties it, later deliveries find it empty and are ignored. When the
 * last continuation is released without any delivery (every input broken, or the context stopped), the state dies and so
 * does the promise unfulfilled, which breaks the result (AS-CM-017).
 *
 * @tparam Ts The result types of the inputs, @c void included.
 */
template<typename... Ts>
class WhenAnyState
{
public:
    using Result = std::variant<StoredValue<Ts>...>;

    /** @brief The future of the first result. Call once, before the first deliver(). */
    [[nodiscard]] Future<Result> future()
    {
        return m_output->future();
    }

    /**
     * @brief Fulfill the result with the value of input @p I, unless another input won already.
     *
     * @tparam I The index of the input.
     */
    template<std::size_t I, typename Value>
    void deliver(Value&& value)
    {
        if (!m_output) {
            return;
        }
        Promise<Result> output = std::move(*m_output);
        m_output.reset();
        output.fulfill(Result{std::in_place_index<I>, std::forward<Value>(value)});
    }

private:
    std::optional<Promise<Result>> m_output{std::in_place};
};

/**
 * @brief Attach the continuation of input @p I, which delivers its result to the shared @p state.
 *
 * Shared by whenAll() and whenAny(): @p State is a WhenAllState or a WhenAnyState. The continuation owns a reference to
 * @p state. A @c void input delivers @c std::monostate.
 */
template<std::size_t I, typename T, typename State>
void attachCompositionInput(const Context& context, Future<T>&& input, const std::shared_ptr<State>& state)
{
    if constexpr (std::is_void_v<T>) {
        std::ignore = input.then(context, [state] { state->template deliver<I>(std::monostate{}); });
    } else {
        std::ignore = input.then(context, [state](T value) { state->template deliver<I>(std::move(value)); });
    }
}

template<typename State, typename... Ts, std::size_t... Is>
void attachCompositionInputs(const Context& context, const std::shared_ptr<State>& state, std::index_sequence<Is...> /*indices*/,
                             Future<Ts>&&... inputs)
{
    (attachCompositionInput<Is>(context, std::move(inputs), state), ...);
}

/**
 * @brief The task that execute() posts: it runs @p f with the copied arguments and fulfills @p promise with the result.
 *
 * Destroying the task unrun, or a throwing @p f, destroys the promise unfulfilled, which breaks the future.
 */
template<typename Result, typename F, typename... Args>
[[nodiscard]] auto makeExecuteTask(Promise<Result> promise, F&& f, Args&&... args)
{
    return [promise = std::move(promise), callable = std::decay_t<F>(std::forward<F>(f)),
            arguments = std::tuple<std::decay_t<Args>...>(std::forward<Args>(args)...)]() mutable {
        if constexpr (std::is_void_v<Result>) {
            std::apply(callable, arguments);
            promise.fulfill();
        } else {
            promise.fulfill(std::apply(callable, arguments));
        }
    };
}

} // namespace as::detail

namespace as {

/**
 * @brief Combine futures into one that becomes ready with all their results.
 *
 * Element @c i of the tuple is the result of input @c i, whatever order the inputs became ready in. A @c Future<void>
 * input contributes @c std::monostate. The result is fulfilled on the executor thread of @p context, never inline: a
 * continuation is attached to each input with then(), so nothing is fulfilled before the executor runs. An input that is
 * a @c FutureExpected is an ordinary value; an error does not short-circuit.
 *
 * If an input is broken, the result never becomes ready. It becomes broken once every input is ready or broken, or when
 * @p context stops, so that the downstream continuation and its captures are released (AS-BK-002). The futures are
 * consumed: each input takes its one continuation, so a second continuation on an input is a contract violation.
 *
 * Calling whenAll() with no futures, or with a nested @c Future<Future<U>>, does not compile. Flatten a nested future
 * with Future::unwrap() first.
 *
 * Combine it with makeTimeout() for the pattern "when all, not earlier than": the result then becomes ready no earlier
 * than the timeout.
 *
 * @code{.cpp}
 * as::Future<std::tuple<int, std::string>> both = as::whenAll(context, loadNumber(), loadName());
 * both.then(context, [](std::tuple<int, std::string> values) {
 *     const auto& [number, name] = values;
 *     show(number, name);
 * });
 * @endcode
 *
 * @param context The context whose executor thread fulfills the result. Stopping it breaks the result.
 * @param inputs The futures to combine, as rvalues.
 * @return A future of the tuple of all results, in argument order.
 */
template<typename... Ts>
    requires(sizeof...(Ts) > 0 && (detail::CompositionResult<Ts> && ...))
[[nodiscard]] Future<std::tuple<detail::StoredValue<Ts>...>> whenAll(const Context& context, Future<Ts>&&... inputs)
{
    auto state = std::make_shared<detail::WhenAllState<Ts...>>();
    Future<std::tuple<detail::StoredValue<Ts>...>> result = state->future();
    detail::attachCompositionInputs(context, state, std::index_sequence_for<Ts...>{}, std::move(inputs)...);
    return result;
}

/**
 * @brief Combine futures into one that becomes ready with the first result.
 *
 * The variant holds the result of the first input to become ready, at the index of that input; results that arrive later
 * are ignored. A @c Future<void> input holds @c std::monostate. If several inputs are already ready when whenAny() is
 * called, the first of them in argument order wins, because ready inputs still post their continuations in argument order.
 * The result is fulfilled exactly once, on the executor thread of @p context, never inline.
 *
 * A broken input is ignored. The result becomes broken only when every input is broken, or when @p context stops before
 * an input is ready, so that the downstream continuation and its captures are released (AS-BK-002). The futures are
 * consumed: each input takes its one continuation, so a second continuation on an input is a contract violation.
 *
 * Calling whenAny() with no futures, or with a nested @c Future<Future<U>>, does not compile. Flatten a nested future
 * with Future::unwrap() first.
 *
 * Combine it with makeTimeout() for the pattern "when any, not later than": the result then becomes ready no later than
 * the timeout.
 *
 * @code{.cpp}
 * as::whenAny(context, fetchFromCache(), fetchFromServer()).then(context, [](std::variant<Data, Data> first) {
 *     show(first.index() == 0 ? std::get<0>(first) : std::get<1>(first));
 * });
 * @endcode
 *
 * @param context The context whose executor thread fulfills the result. Stopping it breaks the result.
 * @param inputs The futures to combine, as rvalues.
 * @return A future of the variant of the first result.
 */
template<typename... Ts>
    requires(sizeof...(Ts) > 0 && (detail::CompositionResult<Ts> && ...))
[[nodiscard]] Future<std::variant<detail::StoredValue<Ts>...>> whenAny(const Context& context, Future<Ts>&&... inputs)
{
    auto state = std::make_shared<detail::WhenAnyState<Ts...>>();
    Future<std::variant<detail::StoredValue<Ts>...>> result = state->future();
    detail::attachCompositionInputs(context, state, std::index_sequence_for<Ts...>{}, std::move(inputs)...);
    return result;
}

/**
 * @brief The result of a makeTimeout() future: an empty tag, which only says that the time has passed (AS-CM-009).
 */
struct Timeout
{};

/**
 * @brief Get a future that becomes ready after a delay.
 *
 * The future becomes ready after @p ms on the clock of the executor of @p context (Executor::now()). A negative @p ms is
 * truncated to zero, so the future is ready on the next run of the executor, never inline. It is a delayed
 * Context::post() that fulfills the promise, not a Timer: nothing cancels it, so a timeout whose future is ignored stays
 * queued until it is due or @p context stops (AS-TM-033). If @p context stops first, the task is skipped, and the future
 * is broken, so a continuation attached to it is released without running.
 *
 * Use it with whenAll() for "when all, not earlier than", and with whenAny() for "when any, not later than"; expiresIn()
 * is the second one for a single future.
 *
 * @code{.cpp}
 * as::makeTimeout(context, std::chrono::seconds{2}).then(context, [](as::Timeout) { retry(); });
 * @endcode
 *
 * @param context The context whose executor delays the fulfillment. Stopping it breaks the future.
 * @param ms The delay; a negative value counts as zero.
 * @return A future of @c as::Timeout.
 */
[[nodiscard]] inline Future<Timeout> makeTimeout(const Context& context, std::chrono::milliseconds ms)
{
    Promise<Timeout> promise;
    Future<Timeout> result = promise.future();
    // Skipping the task by a stop destroys it with the promise, which breaks the future (AS-CM-010).
    context.post(ms, [promise = std::move(promise)]() mutable { promise.fulfill(Timeout{}); });
    return result;
}

/**
 * @brief Become ready with a future's result, or with a Timeout if the delay passes first.
 *
 * It behaves as @c whenAny(context, std::move(future), makeTimeout(context, ms)): the variant holds the result of
 * @p future at index 0, or a @c Timeout at index 1, whichever comes first, and the other is ignored. For a
 * @c Future<void>, index 0 holds @c std::monostate. A broken @p future yields the timeout (AS-CM-017). The result is
 * fulfilled on the executor thread of @p context, never inline. A nested @c Future<Future<U>> does not compile; flatten
 * it with Future::unwrap() first.
 *
 * @code{.cpp}
 * as::expiresIn(context, std::chrono::seconds{5}, fetch()).then(context, [](std::variant<Data, as::Timeout> outcome) {
 *     if (outcome.index() == 1) { reportTimeout(); }
 * });
 * @endcode
 *
 * @param context The context whose executor thread fulfills the result.
 * @param ms The delay; a negative value counts as zero.
 * @param future The future to wait for, as an rvalue.
 * @return A future of the variant of the input result and @c Timeout.
 */
template<typename T>
    requires detail::CompositionResult<T>
[[nodiscard]] Future<std::variant<detail::StoredValue<T>, Timeout>> expiresIn(const Context& context, std::chrono::milliseconds ms,
                                                                              Future<T>&& future)
{
    return whenAny(context, std::move(future), makeTimeout(context, ms));
}

/**
 * @brief Run a function later on the executor of a context, and get its result as a future.
 *
 * @c f(args...) is always posted to the executor of @p context and runs there, never inline, also when execute() is called
 * on the executor's thread (AS-CM-013). The arguments are copied (decayed) into the task, and @p f receives them as
 * lvalues. The result type follows then(): @c void gives a @c Future<void>, and a callable that returns a
 * @c Future<U> gives a @c Future<Future<U>>; flatten it with Future::unwrap() or continue with then().
 *
 * If @p context stops before the task ran, @p f is not invoked, it and its captures are released at the stop, and the
 * future is broken (AS-CM-014). If @p f throws, the future is broken and the exception reaches the exception handler of
 * the executor.
 *
 * @code{.cpp}
 * as::execute(context, [](int n) { return n * 2; }, 21).then(context, [](int answer) { show(answer); });
 * @endcode
 *
 * @param context The context whose executor runs @p f. Stopping it before then breaks the future.
 * @param f The callable. It must be invocable with lvalues of the decayed argument types.
 * @param args The arguments, copied into the task.
 * @return A future of the result of @p f.
 */
template<typename F, typename... Args>
    requires(std::constructible_from<std::decay_t<F>, F> && (std::constructible_from<std::decay_t<Args>, Args> && ...) &&
             std::is_invocable_v<std::decay_t<F>&, std::decay_t<Args>&...>)
[[nodiscard]] Future<std::invoke_result_t<std::decay_t<F>&, std::decay_t<Args>&...>> execute(const Context& context, F&& f, Args&&... args)
{
    using Result = std::invoke_result_t<std::decay_t<F>&, std::decay_t<Args>&...>;
    Promise<Result> promise;
    Future<Result> result = promise.future();
    // Skipping the task by a stop, or a throwing f, destroys the task and with it the promise, which breaks the future.
    context.post(detail::makeExecuteTask(std::move(promise), std::forward<F>(f), std::forward<Args>(args)...));
    return result;
}

/**
 * @brief Offload a function onto a Thread, and get its result as a future.
 *
 * @c f(args...) is posted to @p thread and runs there, in the order of the tasks posted to the thread (AS-CM-015). The
 * arguments are copied (decayed) into the task, and @p f receives them as lvalues. The promise is fulfilled on that
 * Thread; a continuation attached to the returned future runs on the executor of its own context, as for every future.
 * The result type is the one of execute(const Context&, F&&, Args&&...).
 *
 * This is how work is offloaded: there is no thread pool in v1, and each Thread runs its tasks one after the other. If
 * @p f throws, the exception escapes the thread's executor and the process terminates, as for any task of a Thread.
 *
 * Posting to a joined Thread is a contract violation, as for Thread::post().
 *
 * @code{.cpp}
 * as::Thread thread{"compute"};
 * as::Context context;
 * as::execute(thread, [](int n) { return syncFibonacci(n); }, 40).then(context, [](int result) {
 *     show(result); // runs on the context's executor, not on the Thread
 * });
 * @endcode
 *
 * @param thread The Thread that runs @p f.
 * @param f The callable. It must be invocable with lvalues of the decayed argument types.
 * @param args The arguments, copied into the task.
 * @return A future of the result of @p f.
 */
template<typename F, typename... Args>
    requires(std::constructible_from<std::decay_t<F>, F> && (std::constructible_from<std::decay_t<Args>, Args> && ...) &&
             std::is_invocable_v<std::decay_t<F>&, std::decay_t<Args>&...>)
[[nodiscard]] Future<std::invoke_result_t<std::decay_t<F>&, std::decay_t<Args>&...>> execute(Thread& thread, F&& f, Args&&... args)
{
    using Result = std::invoke_result_t<std::decay_t<F>&, std::decay_t<Args>&...>;
    Promise<Result> promise;
    Future<Result> result = promise.future();
    thread.post(detail::makeExecuteTask(std::move(promise), std::forward<F>(f), std::forward<Args>(args)...));
    return result;
}

} // namespace as
