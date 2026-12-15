// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/detail/task_runner.h"

#include "as/assert.h"
#include "as/log/log.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <mutex>
#include <utility>

namespace as::detail {

std::chrono::milliseconds dueTime(std::chrono::milliseconds now, std::chrono::milliseconds delay) noexcept
{
    using std::chrono::milliseconds;
    const auto truncated = std::max(delay, milliseconds::zero());
    if (now > milliseconds::zero() && truncated > milliseconds::max() - now) {
        return milliseconds::max();
    }
    return now + truncated;
}

namespace {

std::chrono::milliseconds steadyNow()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch());
}

void warnIfExceeded(std::chrono::milliseconds limit, std::chrono::milliseconds measured, bool queueWait)
{
    if (limit <= std::chrono::milliseconds::zero() || measured <= limit) {
        return;
    }
    const auto measuredMs = std::chrono::duration<double, std::milli>(measured);
    if (queueWait) {
        log::warn(log::libraryContext(), "Event queue congested: Task was queued for {}", measuredMs.count());
    } else {
        log::warn(log::libraryContext(), "Event handling stalled: Task execution took {}", measuredMs.count());
    }
}

void logTaskException(const std::exception_ptr& error)
{
    try {
        std::rethrow_exception(error);
    } catch (const std::exception& e) {
        log::error(log::libraryContext(), "A task threw an exception: {}", e.what());
    } catch (...) {
        log::error(log::libraryContext(), "A task threw an exception that is not a std::exception");
    }
}

} // namespace

TaskRunner::TaskRunner(SlowTaskLimits limits, Clock clock)
    : m_limits{limits}
    , m_clock{clock ? std::move(clock) : Clock{steadyNow}}
{}

std::chrono::milliseconds TaskRunner::now() const
{
    return m_clock();
}

TaskRunner::Running::Running(TaskRunner& runner)
    : m_runner{runner}
{
    // The stop request is cleared before the thread is published, so a stop() that sees the executor running is kept.
    m_runner.m_stopRequested.store(false);
    auto idle = std::thread::id{};
    const bool entered = m_runner.m_runningThread.compare_exchange_strong(idle, std::this_thread::get_id());
    assertThat(entered, "Executor::run() or poll() called while the executor is already running");
}

TaskRunner::Running::~Running()
{
    m_runner.m_runningThread.store(std::thread::id{});
}

std::uint64_t TaskRunner::post(std::chrono::milliseconds now, std::chrono::milliseconds delay, Task task)
{
    return m_queue.push(dueTime(now, delay), std::move(task));
}

void TaskRunner::drop(std::uint64_t sequence) noexcept
{
    m_queue.drop(sequence);
}

void TaskRunner::stop(int exitCode) noexcept
{
    if (m_runningThread.load() == std::thread::id{}) {
        return;
    }
    m_exitCode.store(exitCode);
    m_stopRequested.store(true);
}

void TaskRunner::setExceptionHandler(ExceptionHandler handler)
{
    assertThat(static_cast<bool>(handler), "Executor::setExceptionHandler() called with an empty handler");
    const std::scoped_lock lock{m_handlerMutex};
    assertThat(m_runningThread.load() == std::thread::id{}, "Executor::setExceptionHandler() called while the executor is running");
    m_exceptionHandler = std::move(handler);
}

bool TaskRunner::isThisThread() const noexcept
{
    return m_runningThread.load() == std::this_thread::get_id();
}

bool TaskRunner::isRunning() const noexcept
{
    return m_runningThread.load() != std::thread::id{};
}

std::optional<std::chrono::milliseconds> TaskRunner::nextDueTime() const
{
    return m_queue.nextDueTime();
}

bool TaskRunner::stopRequested() const noexcept
{
    return m_stopRequested.load();
}

int TaskRunner::exitCode() const noexcept
{
    return m_exitCode.load();
}

bool TaskRunner::runNextDue(std::chrono::milliseconds now)
{
    return runNextDuePushedBefore(now, std::numeric_limits<std::uint64_t>::max());
}

bool TaskRunner::poll(std::chrono::milliseconds now)
{
    const Running running{*this};
    return runPostedAndDue(now);
}

bool TaskRunner::runPostedAndDue(std::chrono::milliseconds now)
{
    assertThat(isThisThread(), "TaskRunner::runPostedAndDue() called outside a running scope");
    const auto pushedBefore = m_queue.pushedCount();
    bool ranAny = false;
    while (!stopRequested() && runNextDuePushedBefore(now, pushedBefore)) {
        ranAny = true;
    }
    return ranAny;
}

bool TaskRunner::runNextDuePushedBefore(std::chrono::milliseconds now, std::uint64_t pushedBefore)
{
    auto dueTask = m_queue.popDue(now, pushedBefore);
    if (!dueTask) {
        return false;
    }
    runTask(dueTask->task, dueTask->due, now);
    return true;
}

void TaskRunner::runTask(Task& task, std::chrono::milliseconds due, std::chrono::milliseconds now)
{
    warnIfExceeded(m_limits.maxWaitInQueueTime, now - due, true);
    const auto start = m_clock();
    try {
        task();
    } catch (...) {
        handleException(std::current_exception());
        return;
    }
    warnIfExceeded(m_limits.maxTaskExecutionTime, m_clock() - start, false);
}

void TaskRunner::discardQueued() noexcept
{
    m_queue.discardAll();
}

void TaskRunner::handleException(const std::exception_ptr& error)
{
    logTaskException(error);
    // The handler is moved out for the call, so that no lock is held while it runs.
    ExceptionHandler handler;
    {
        const std::scoped_lock lock{m_handlerMutex};
        handler = std::move(m_exceptionHandler);
    }
    const auto restore = [this, &handler]() noexcept {
        const std::scoped_lock lock{m_handlerMutex};
        m_exceptionHandler = std::move(handler);
    };
    try {
        handler(error);
    } catch (...) {
        restore();
        m_queue.discardAll();
        throw;
    }
    restore();
}

} // namespace as::detail
