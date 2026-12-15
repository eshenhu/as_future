// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/event_loop.h"

#include "as/detail/timer.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace as {

namespace {

// Longer waits are split, so that converting the remaining time to the clock's resolution cannot overflow.
constexpr std::chrono::milliseconds maxWaitSlice = std::chrono::hours{1};

} // namespace

EventLoop::EventLoop(SlowTaskLimits limits)
    : m_runner{limits}
{}

EventLoop::EventLoop(SlowTaskLimits limits, Clock clock)
    : m_runner{limits, std::move(clock)}
{}

void EventLoop::post(Task task) noexcept
{
    post(Delay::zero(), std::move(task));
}

void EventLoop::post(Delay delay, Task task) noexcept
{
    std::ignore = m_runner.post(now(), delay, std::move(task));
    wakeUp();
}

std::unique_ptr<Timer> EventLoop::makeTimer(Timer::Interval interval, Timer::Task task)
{
    return detail::createTimer(m_runner, interval, std::move(task));
}

int EventLoop::run()
{
    const detail::TaskRunner::Running running{m_runner};
    while (!m_runner.stopRequested()) {
        if (!m_runner.runNextDue(now())) {
            waitForWork();
        }
    }
    return m_runner.exitCode();
}

void EventLoop::stop() noexcept
{
    stop(0);
}

void EventLoop::stop(int exitCode) noexcept
{
    m_runner.stop(exitCode);
    wakeUp();
}

bool EventLoop::poll()
{
    return m_runner.poll(now());
}

std::chrono::milliseconds EventLoop::now() const noexcept
{
    return m_runner.now();
}

void EventLoop::setExceptionHandler(ExceptionHandler handler) noexcept
{
    m_runner.setExceptionHandler(std::move(handler));
}

bool EventLoop::isThisThread() const noexcept
{
    return m_runner.isThisThread();
}

bool EventLoop::isRunning() const noexcept
{
    return m_runner.isRunning();
}

void EventLoop::discardQueuedTasks() noexcept
{
    m_runner.discardQueued();
}

void EventLoop::wakeUp() noexcept
{
    {
        const std::scoped_lock lock{m_mutex};
        m_wakeUpRequested = true;
    }
    m_wakeUp.notify_one();
}

void EventLoop::waitForWork()
{
    std::unique_lock lock{m_mutex};
    const auto requested = [this] { return m_wakeUpRequested; };
    if (const auto due = m_runner.nextDueTime()) {
        m_wakeUp.wait_for(lock, std::min(*due - now(), maxWaitSlice), requested);
    } else {
        m_wakeUp.wait(lock, requested);
    }
    m_wakeUpRequested = false;
}

EventLoopFactory::EventLoopFactory(SlowTaskLimits limits)
    : m_limits{limits}
{}

EventLoopFactory::EventLoopFactory(SlowTaskLimits limits, EventLoop::Clock clock)
    : m_limits{limits}
    , m_clock{std::move(clock)}
{}

std::shared_ptr<Executor> EventLoopFactory::makeExecutor()
{
    if (m_clock) {
        return std::make_shared<EventLoop>(m_limits, m_clock);
    }
    return std::make_shared<EventLoop>(m_limits);
}

} // namespace as
