// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"

#include "as/assert.h"

#include <memory>
#include <utility>

namespace as {

namespace {

/** @brief Abort unless @p operation, a reset or a destruction, may stop the context of @p state now (ADR-0009). */
void assertMayStop(const detail::ContextState& state, const char* operation)
{
    const Executor& executor = *state.executor();
    assertThat(!executor.isRunning() || executor.isThisThread(),
               "{} called off the executor thread while the executor runs: do it on the executor thread, or after it stopped", operation);
    assertThat(!state.isInsideCallback(),
               "{} called from a callable of the same context (a task, bind, then or onStop handler): do it after the callable returns",
               operation);
}

} // namespace

Context::Context()
    : Context{Executor::thisThread()}
{}

Context::Context(std::shared_ptr<Executor> executor)
{
    assertThat(executor != nullptr, "Context constructed with a null executor");
    m_state = std::make_shared<detail::ContextState>(std::move(executor));
}

// NOLINTNEXTLINE(bugprone-exception-escape): a contract violation aborts, the log call in assertMayStop() never lets an exception out
Context::~Context()
{
    assertMayStop(*m_state, "Context::~Context()");
    m_state->requestStop();
}

const std::shared_ptr<Executor>& Context::executor() const noexcept
{
    return m_state->executor();
}

bool Context::isThisThread() const noexcept
{
    return m_state->executor()->isThisThread();
}

namespace {

/** @brief Wrap @p task in a slot that the stop of @p state empties, and return the task that runs the slot. */
Executor::Task makeStoppableTask(const detail::ContextState& state, Executor::Task task)
{
    auto slot = std::make_shared<detail::StopSlot<Executor::Task>>(state, std::move(task));
    return [slot = std::move(slot)] {
        if (auto taken = slot->take()) {
            const detail::ContextState::CallbackScope scope{slot->callbackDepth()};
            (*taken)();
        }
    };
}

} // namespace

void Context::post(Executor::Task task) const
{
    m_state->executor()->post(makeStoppableTask(*m_state, std::move(task)));
}

void Context::post(Executor::Delay delay, Executor::Task task) const
{
    m_state->executor()->post(delay, makeStoppableTask(*m_state, std::move(task)));
}

void Context::reset()
{
    assertMayStop(*m_state, "Context::reset()");
    // The new state is installed first, so work that a releasing destructor posts lands in the new generation.
    const std::shared_ptr<detail::ContextState> old = std::exchange(m_state, m_state->makeSuccessor());
    old->requestStop();
}

void Context::onStop(Executor::Task f)
{
    m_state->addStopHandler(std::move(f));
}

} // namespace as
