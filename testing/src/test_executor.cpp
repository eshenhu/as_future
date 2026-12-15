// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/testing/test_executor.h"

#include "as/assert.h"
#include "as/detail/timer.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace as::testing {

namespace {

// Longer waits are split, so that converting the remaining time to the clock's resolution cannot overflow.
constexpr std::chrono::milliseconds maxWaitSlice = std::chrono::hours{1};

} // namespace

TestExecutor::TestExecutor(SlowTaskLimits limits)
    : TestExecutor{limits, Clock{}}
{}

TestExecutor::TestExecutor(SlowTaskLimits limits, Clock clock)
    : m_hasVirtualClock{!clock}
    , m_runner{limits, clock ? std::move(clock) : Clock{[this] { return std::chrono::milliseconds{m_virtualMilliseconds.load()}; }}}
{}

void TestExecutor::post(Task task) noexcept
{
    post(Delay::zero(), std::move(task));
}

void TestExecutor::post(Delay delay, Task task) noexcept
{
    std::ignore = m_runner.post(now(), delay, std::move(task));
    wakeUp();
}

std::unique_ptr<Timer> TestExecutor::makeTimer(Timer::Interval interval, Timer::Task task)
{
    return detail::createTimer(m_runner, interval, std::move(task));
}

int TestExecutor::run()
{
    const detail::TaskRunner::Running running{m_runner};
    while (!m_runner.stopRequested()) {
        if (!m_runner.runNextDue(now())) {
            waitForWork();
        }
    }
    return m_runner.exitCode();
}

void TestExecutor::stop() noexcept
{
    stop(0);
}

void TestExecutor::stop(int exitCode) noexcept
{
    m_runner.stop(exitCode);
    wakeUp();
}

bool TestExecutor::poll()
{
    return m_runner.poll(now());
}

std::chrono::milliseconds TestExecutor::now() const noexcept
{
    return m_runner.now();
}

void TestExecutor::setExceptionHandler(ExceptionHandler handler) noexcept
{
    m_runner.setExceptionHandler(std::move(handler));
}

bool TestExecutor::isThisThread() const noexcept
{
    return m_runner.isThisThread();
}

bool TestExecutor::isRunning() const noexcept
{
    return m_runner.isRunning();
}

std::size_t TestExecutor::processEvents()
{
    return processUntil(std::nullopt, nullptr);
}

std::size_t TestExecutor::processEvents(std::chrono::milliseconds step)
{
    return processUntil(step, nullptr);
}

std::size_t TestExecutor::processEvents(StopPredicate stopWhen)
{
    return processUntil(std::nullopt, &stopWhen);
}

std::size_t TestExecutor::processEvents(std::chrono::milliseconds step, StopPredicate stopWhen)
{
    return processUntil(step, &stopWhen);
}

void TestExecutor::stopProcessEvents() noexcept
{
    stop(0);
}

void TestExecutor::discardQueuedTasks() noexcept
{
    m_runner.discardQueued();
}

std::size_t TestExecutor::processUntil(std::optional<std::chrono::milliseconds> step, StopPredicate* stopWhen)
{
    assertThat(!step || m_hasVirtualClock, "processEvents() with a time step called on a TestExecutor that uses an injected clock");
    const detail::TaskRunner::Running running{m_runner};
    const auto end = step ? detail::dueTime(now(), *step) : std::chrono::milliseconds::zero();
    std::size_t ran = 0;
    bool completed = true;
    while (true) {
        if (m_runner.stopRequested() || (stopWhen != nullptr && (*stopWhen)())) {
            completed = false;
            break;
        }
        const auto due = m_runner.nextDueTime();
        if (!due || *due > (step ? end : now())) {
            break;
        }
        if (step) {
            advanceTo(*due);
        }
        if (!m_runner.runNextDue(now())) {
            break;
        }
        ++ran;
    }
    if (step && completed) {
        advanceTo(end);
    }
    return ran;
}

void TestExecutor::advanceTo(std::chrono::milliseconds time) noexcept
{
    if (time.count() > m_virtualMilliseconds.load()) {
        m_virtualMilliseconds.store(time.count());
    }
}

void TestExecutor::wakeUp() noexcept
{
    {
        const std::scoped_lock lock{m_mutex};
        m_wakeUpRequested = true;
    }
    m_wakeUp.notify_one();
}

void TestExecutor::waitForWork()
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

TestExecutorFactory::TestExecutorFactory()
    : m_testThread{std::this_thread::get_id()}
    , m_executor{std::make_shared<TestExecutor>()}
{}

std::shared_ptr<Executor> TestExecutorFactory::makeExecutor()
{
    assertThat(std::this_thread::get_id() == m_testThread,
               "The test runtime has exactly one executor, on the test thread. An executor cannot be created on another thread, so "
               "inject the executor into the code that owns the thread");
    return m_executor;
}

const std::shared_ptr<TestExecutor>& TestExecutorFactory::executor() const noexcept
{
    return m_executor;
}

TestExecutor& testExecutor()
{
    auto* const executor = dynamic_cast<TestExecutor*>(Executor::thisThread().get());
    assertThat(executor != nullptr, "The executor of this thread is not a TestExecutor; derive the test from as::testing::Test");
    return *executor;
}

std::size_t processEvents()
{
    return testExecutor().processEvents();
}

std::size_t processEvents(std::chrono::milliseconds step)
{
    return testExecutor().processEvents(step);
}

std::size_t processEvents(TestExecutor::StopPredicate stopWhen)
{
    return testExecutor().processEvents(std::move(stopWhen));
}

std::size_t processEvents(std::chrono::milliseconds step, TestExecutor::StopPredicate stopWhen)
{
    return testExecutor().processEvents(step, std::move(stopWhen));
}

void stopProcessEvents()
{
    testExecutor().stopProcessEvents();
}

} // namespace as::testing
