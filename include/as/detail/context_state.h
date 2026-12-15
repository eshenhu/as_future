// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"
#include "as/executor.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <stop_token>
#include <utility>
#include <vector>

namespace as::detail {

/**
 * @brief The state a Context shares with everything bound to it: its executor and its internal stop source.
 *
 * The stop source is internal (ADR-0002, ADR-0009). It finds every callable that belongs to the context without a
 * registry: each callable lives in a StopSlot that registers a @c std::stop_callback on this state's token.
 */
class ContextState
{
public:
    /**
     * @brief Create the state of a context bound to @p executor.
     *
     * @param executor The executor that runs the callables of the context. Must not be null.
     */
    explicit ContextState(std::shared_ptr<Executor> executor)
        : m_executor{std::move(executor)}
        , m_callbackDepth{std::make_shared<std::size_t>(0)}
    {}

    /**
     * @brief Create the state of the next generation of the same context, for reset().
     *
     * The successor has a fresh stop source and no handlers, but shares the callback depth, so a handler that runs while
     * the old state stops and calls reset() on its own context still counts as running inside a callable (AS-CX-026).
     *
     * @return The new state, bound to the same executor.
     */
    [[nodiscard]] std::shared_ptr<ContextState> makeSuccessor() const
    {
        auto successor = std::make_shared<ContextState>(m_executor);
        successor->m_callbackDepth = m_callbackDepth;
        return successor;
    }

    /**
     * @brief Counts the callables of the context that run at this moment, so that reset() and the destructor can abort when
     *        they are called from one of them (AS-CX-026).
     *
     * The counter is a plain integer: callables only run on the executor thread, and the stopping thread checks it only
     * after it checked that no other thread can be running one (AS-CX-025). Created on the stack around a user callable,
     * it is released also when the callable throws.
     */
    class CallbackScope
    {
    public:
        /** @param depth The counter of the context, from ContextState::callbackDepth() or StopSlot::callbackDepth(). */
        explicit CallbackScope(std::size_t& depth) noexcept
            : m_depth{&depth}
        {
            ++*m_depth;
        }

        ~CallbackScope()
        {
            --*m_depth;
        }

        CallbackScope(const CallbackScope&) = delete;
        CallbackScope& operator=(const CallbackScope&) = delete;
        CallbackScope(CallbackScope&&) = delete;
        CallbackScope& operator=(CallbackScope&&) = delete;

    private:
        std::size_t* m_depth;
    };

    /** @brief The owner of the counter, for a StopSlot that must keep it alive. */
    [[nodiscard]] const std::shared_ptr<std::size_t>& sharedCallbackDepth() const noexcept
    {
        return m_callbackDepth;
    }

    /** @brief The counter that CallbackScope increments. It is shared by all generations of a context. */
    [[nodiscard]] std::size_t& callbackDepth() const noexcept
    {
        return *m_callbackDepth;
    }

    /** @brief Whether a callable of the context runs at this moment. */
    [[nodiscard]] bool isInsideCallback() const noexcept
    {
        return *m_callbackDepth != 0;
    }

    /** @brief The executor the context is bound to. */
    [[nodiscard]] const std::shared_ptr<Executor>& executor() const noexcept
    {
        return m_executor;
    }

    /** @brief The token whose stop invalidates everything bound to the context. */
    [[nodiscard]] std::stop_token stopToken() const noexcept
    {
        return m_stop.get_token();
    }

    /**
     * @brief Keep @p handler, to run it when the context stops.
     *
     * Like every member of the context, this is only called by its owner, so the list needs no lock.
     *
     * @param handler The handler. It runs once, in registration order.
     */
    void addStopHandler(Executor::Task handler)
    {
        m_stopHandlers.push_back(std::move(handler));
    }

    /**
     * @brief Invalidate everything bound to the context.
     *
     * Runs the stop callbacks that empty the callable slots, then the stop handlers in registration order, all on the
     * calling thread. Each handler is destroyed right after it ran, so its captures are released at the stop. The whole
     * stop counts as running inside a callable, so a handler or a releasing destructor cannot reset or destroy the context.
     */
    void requestStop() noexcept
    {
        const CallbackScope scope{callbackDepth()};
        m_stop.request_stop();
        std::vector<Executor::Task> handlers;
        handlers.swap(m_stopHandlers);
        for (Executor::Task& stored : handlers) {
            Executor::Task handler{std::move(stored)};
            handler();
        }
    }

private:
    std::shared_ptr<Executor> m_executor;
    std::stop_source m_stop;
    std::vector<Executor::Task> m_stopHandlers;
    std::shared_ptr<std::size_t> m_callbackDepth;
};

/**
 * @brief A callable together with the stop callback that empties it.
 *
 * The slot is a plain @c std::optional with no mutex, no atomic and no phase flag: take() and the stop callback only run
 * on the context's executor thread, so they are serialized (ADR-0009). A one-shot callable is moved out with take()
 * before it is invoked. When the context stops, the callback destroys the callable, and so releases its captures, on the
 * thread that stops the context, even if a task that would have run it is still queued.
 *
 * The stop callback never takes a mutex of the code that owns the slot, and the slot is never destroyed while a lock is
 * held.
 *
 * @tparam F The type of the callable.
 */
template<typename F>
class StopSlot
{
public:
    /**
     * @brief Create the slot and register its stop callback.
     *
     * If the token is already stopped, the callable is destroyed before the constructor returns.
     *
     * @param state The state of the context. The slot only keeps its executor as a plain pointer, because a queued task
     *        that owns the slot must not keep the executor alive.
     * @param callable The callable to keep.
     */
    StopSlot(const ContextState& state, F callable)
        : m_callable{std::move(callable)}
        , m_executor{state.executor().get()}
        , m_depth{state.sharedCallbackDepth()}
        , m_callback{state.stopToken(), Retire{this}}
    {}

    StopSlot(const StopSlot&) = delete;
    StopSlot& operator=(const StopSlot&) = delete;
    StopSlot(StopSlot&&) = delete;
    StopSlot& operator=(StopSlot&&) = delete;
    ~StopSlot() = default;

    /**
     * @brief Move the callable out, so that the caller can invoke it once.
     *
     * @return The callable, or @c std::nullopt if the context stopped first or it was taken already.
     */
    [[nodiscard]] std::optional<F> take() noexcept
    {
        assertOnExecutorThread();
        std::optional<F> taken{std::move(m_callable)};
        m_callable.reset();
        return taken;
    }

    /**
     * @brief Borrow the callable, so that the caller can invoke it any number of times (multi-shot, AS-CX-016).
     *
     * The pointer is only valid until the context stops. Like take(), this only runs on the context's executor thread.
     *
     * @return The callable, or @c nullptr if the context stopped first.
     */
    [[nodiscard]] F* get() noexcept
    {
        assertOnExecutorThread();
        return m_callable ? &*m_callable : nullptr;
    }

private:
    struct Retire
    {
        StopSlot* slot;

        void operator()() const noexcept
        {
            slot->assertOnExecutorThread();
            slot->m_callable.reset();
        }
    };

public:
    /** @brief The callback depth of the context the slot belongs to. The slot keeps the counter alive, not the state. */
    [[nodiscard]] std::size_t& callbackDepth() const noexcept
    {
        return *m_depth;
    }

private:
    void assertOnExecutorThread() const noexcept
    {
        assertThat(!m_executor->isRunning() || m_executor->isThisThread(),
                   "A callable of a context was run or released off the executor thread while the executor runs");
    }

    std::optional<F> m_callable;
    const Executor* m_executor;
    std::shared_ptr<std::size_t> m_depth;
    std::stop_callback<Retire> m_callback;
};

} // namespace as::detail
