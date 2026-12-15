// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"
#include "as/context.h"
#include "as/detail/context_state.h"
#include "as/detail/shared_state.h"
#include "as/executor.h"

#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace as::detail {

/**
 * @brief Run a continuation with the value of its source and fulfill its output promise with the result.
 *
 * @tparam T The result type of the source future.
 * @tparam F The type of the continuation.
 * @tparam U The result type of the continuation.
 */
template<typename T, typename F, typename U>
void invokeContinuation(F& callable, Promise<U>& output, StoredValue<T>&& value)
{
    if constexpr (std::is_void_v<T>) {
        if constexpr (std::is_void_v<U>) {
            callable();
            output.fulfill();
        } else {
            output.fulfill(callable());
        }
    } else {
        if constexpr (std::is_void_v<U>) {
            callable(std::move(value));
            output.fulfill();
        } else {
            output.fulfill(callable(std::move(value)));
        }
    }
}

/**
 * @brief What Future::then() keeps for one continuation: the callable and the promise of the future that then() returned.
 *
 * Destroying a job without running it destroys the output promise unfulfilled, which breaks the downstream (AS-BK-002).
 */
template<typename F, typename U>
struct ContinuationJob
{
    F callable;
    Promise<U> output;
};

/**
 * @brief The continuation that Future::whenOk() hands to then(): calls @c callable on success, forwards the error otherwise.
 *
 * @tparam Outcome The @c Expected<V, E> that the source future holds.
 * @tparam F The type of the whenOk() continuation.
 */
template<typename Outcome, typename F>
struct WhenOkInvoker
{
    using Result = typename WhenOkTraits<Outcome, F>::Result;

    F callable;

    Result operator()(Outcome outcome)
    {
        if (!outcome.has_value()) {
            using Forwarded = typename WhenOkOutcome<Result>::Type;
            return Result(Forwarded(unexpect, std::move(outcome).error()));
        }
        if constexpr (std::is_void_v<typename Outcome::value_type>) {
            return callable();
        } else {
            return callable(std::move(outcome).value());
        }
    }
};

/**
 * @brief The continuation that Future::then() attaches to the source state: it hands the value to the context's executor.
 *
 * When the value arrives, operator() posts a task that runs the job. When the source state breaks instead, the delivery is
 * destroyed unrun, and so would be the job, with its captures, on whatever thread breaks the chain. The destructor keeps
 * the affinity of ADR-0009 instead (AS-BK-015): unless that thread runs or owns the executor of the job's context
 * (Executor::thisThread()), or the context stopped already (the stop released the job), the last reference to the job moves into a task
 * posted to that executor, which drops it there.
 *
 * @tparam Value The value type that the source state delivers.
 * @tparam Job The type of the job in the slot.
 */
template<typename Value, typename Job>
class ContinuationDelivery
{
public:
    /**
     * @param slot The slot that holds the job, shared with the stop callback of the context.
     * @param state The state of the context the continuation belongs to.
     */
    ContinuationDelivery(std::shared_ptr<StopSlot<Job>> slot, std::shared_ptr<ContextState> state)
        : m_slot{std::move(slot)}
        , m_state{std::move(state)}
    {}

    ContinuationDelivery(const ContinuationDelivery&) = delete;
    ContinuationDelivery& operator=(const ContinuationDelivery&) = delete;
    ContinuationDelivery(ContinuationDelivery&&) noexcept = default;

    ContinuationDelivery& operator=(ContinuationDelivery&& other) noexcept
    {
        if (this != &other) {
            releaseJob();
            m_slot = std::move(other.m_slot);
            m_state = std::move(other.m_state);
        }
        return *this;
    }

    ~ContinuationDelivery()
    {
        releaseJob();
    }

    /** @brief Post the job to the executor of the context, to run with @p value. */
    void operator()(StoredValue<Value> value)
    {
        const std::shared_ptr<ContextState> state = std::move(m_state);
        state->executor()->post([slot = std::move(m_slot), value = std::move(value)]() mutable {
            std::optional<Job> job = slot->take();
            if (!job) {
                return;
            }
            const ContextState::CallbackScope scope{slot->callbackDepth()};
            invokeContinuation<Value>(job->callable, job->output, std::move(value));
        });
    }

private:
    void releaseJob()
    {
        if (m_slot == nullptr) {
            return;
        }
        const std::shared_ptr<Executor>& executor = m_state->executor();
        // The context belongs to the breaking thread when that thread runs its executor, or when it is the executor that the
        // thread owns but is not driving at the moment (a test, or code before run()). A stopped context holds no job.
        const bool isReleasedHere = executor->isThisThread() || m_state->stopToken().stop_requested() || executor == Executor::thisThread();
        if (isReleasedHere) {
            m_slot.reset();
            return;
        }
        executor->post([slot = std::move(m_slot)] {});
    }

    std::shared_ptr<StopSlot<Job>> m_slot;
    std::shared_ptr<ContextState> m_state;
};

} // namespace as::detail

namespace as {

template<typename T>
template<typename F>
    requires detail::ThenCallable<T, F>
Future<typename detail::ContinuationTraits<T, std::decay_t<F>>::Result> Future<T>::then(const Context& context, F&& f) const
{
    using Callable = std::decay_t<F>;
    using Result = typename detail::ContinuationTraits<T, Callable>::Result;
    using Value = detail::ThenValue<T>;
    using Job = detail::ContinuationJob<Callable, Result>;
    using Slot = detail::StopSlot<Job>;
    Promise<Result> output;
    Future<Result> result = output.future();
    const std::shared_ptr<detail::ContextState>& contextState = detail::ContextAccess::state(context);
    // The slot registers on the stop token: stopping the context destroys the job, with its captures and output promise,
    // even while no value has arrived yet (AS-BK-003).
    auto slot = std::make_shared<Slot>(*contextState, Job{Callable(std::forward<F>(f)), std::move(output)});
    typename detail::SharedState<Value>::Continuation deliver = detail::ContinuationDelivery<Value, Job>{std::move(slot), contextState};
    if constexpr (detail::isFuture<T>) {
        // A nested future first waits for the inner future, then hops once (AS-FP-018). A broken outer or inner state
        // destroys `deliver`, which releases the job and breaks the result (AS-BK-002, AS-BK-007).
        state()->attach([deliver = std::move(deliver)](detail::StoredValue<T> inner) mutable {
            detail::FutureAccess::state(inner)->attach(std::move(deliver));
        });
    } else {
        state()->attach(std::move(deliver));
    }
    return result;
}

template<typename T>
template<typename F>
    requires detail::WhenOkCallable<detail::ThenValue<T>, F>
Future<typename detail::WhenOkTraits<detail::ThenValue<T>, std::decay_t<F>>::Result> Future<T>::whenOk(const Context& context, F&& f) const
{
    using Callable = std::decay_t<F>;
    // A nested future is already flattened by then(), which hands over the inner Expected after a single hop (AS-WO-006).
    return then(context, detail::WhenOkInvoker<detail::ThenValue<T>, Callable>{Callable(std::forward<F>(f))});
}

template<typename T>
Future<detail::ThenValue<T>> Future<T>::unwrap(const Context& context) const
    requires detail::isFuture<T>
{
    using Value = detail::ThenValue<T>;
    if constexpr (std::is_void_v<Value>) {
        return then(context, [] {});
    } else {
        return then(context, [](Value value) { return value; });
    }
}

template<typename T>
template<typename F>
    requires detail::MapCallable<T, F>
Future<typename detail::ContinuationTraits<T, std::decay_t<F>>::Result> Future<T>::map(F&& f) const
{
    using Callable = std::decay_t<F>;
    using Result = typename detail::ContinuationTraits<T, Callable>::Result;
    Promise<Result> output;
    Future<Result> result = output.future();
    state()->attach([callable = Callable(std::forward<F>(f)), output = std::move(output)](detail::StoredValue<T> value) mutable {
        detail::invokeContinuation<T>(callable, output, std::move(value));
    });
    return result;
}

} // namespace as
