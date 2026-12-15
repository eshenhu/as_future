// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/task_runner.h"
#include "as/executor.h"
#include "as/executor_factory.h"
#include "as/function.h"
#include "as/slow_task_limits.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace as::testing {

/**
 * @brief The executor of the test runtime, with a virtual clock.
 *
 * A TestExecutor never waits for real time. Its clock, now(), starts at zero and only moves when processEvents() with
 * a time step advances it, so a delayed task or a timer becomes due without sleeping. It shares the task queue and the
 * one timer implementation with every other executor.
 *
 * The slow-task warnings are off by default: the virtual clock jumps, and a jump is not a stalled task.
 *
 * run() works as for EventLoop, and so waits in real time for a task to be posted or for stop(). It does not advance
 * the virtual clock: a test that needs delayed tasks to run uses processEvents().
 *
 * @par Thread-safety
 * All members except run(), poll() and the processEvents() overloads are thread-safe, as for every Executor.
 *
 * @code{.cpp}
 * TEST_F(as::testing::Test, DelayedTaskRunsAfterTheStep)
 * {
 *     bool ran = false;
 *     as::Executor::thisThread()->post(std::chrono::seconds{5}, [&ran] { ran = true; });
 *     as::testing::processEvents(std::chrono::seconds{4});
 *     EXPECT_FALSE(ran);
 *     as::testing::processEvents(std::chrono::seconds{1});
 *     EXPECT_TRUE(ran);
 * }
 * @endcode
 *
 * @see processEvents(), TestExecutorFactory, Test
 */
class TestExecutor final : public Executor
{
public:
    /** @brief A clock that replaces the virtual one. Used by the conformance suites; see the second constructor. */
    using Clock = detail::TaskRunner::Clock;

    /** @brief Tells processEvents() to return before it runs the next task, when it returns @c true. */
    using StopPredicate = MoveOnlyFunction<bool()>;

    /**
     * @brief Create an executor with a virtual clock at time zero.
     *
     * @param limits The slow-task thresholds. The default disables both checks.
     */
    explicit TestExecutor(SlowTaskLimits limits = disabledLimits());

    /**
     * @brief Create an executor that reads time from @p clock instead of the virtual clock.
     *
     * The conformance suites use this to run the executor and timer rules against a real or an injected clock. The
     * processEvents() overloads with a time step are a contract violation on such an executor.
     *
     * @param limits The slow-task thresholds.
     * @param clock The clock. An empty clock uses the virtual one, as the first constructor does.
     */
    TestExecutor(SlowTaskLimits limits, Clock clock);

    ~TestExecutor() override = default;

    TestExecutor(const TestExecutor&) = delete;
    TestExecutor& operator=(const TestExecutor&) = delete;
    TestExecutor(TestExecutor&&) = delete;
    TestExecutor& operator=(TestExecutor&&) = delete;

    /** @copydoc Executor::post(Task) */
    void post(Task task) noexcept override;

    /** @copydoc Executor::post(Delay,Task) */
    void post(Delay delay, Task task) noexcept override;

    /** @copydoc Executor::makeTimer */
    [[nodiscard]] std::unique_ptr<Timer> makeTimer(Timer::Interval interval, Timer::Task task) override;

    /** @copydoc Executor::run() */
    [[nodiscard]] int run() override;

    /** @copydoc Executor::stop() */
    void stop() noexcept override;

    /** @copydoc Executor::stop(int) */
    void stop(int exitCode) noexcept override;

    /** @copydoc Executor::poll() */
    [[nodiscard]] bool poll() override;

    /** @copydoc Executor::now() */
    [[nodiscard]] std::chrono::milliseconds now() const noexcept override;

    /** @copydoc Executor::setExceptionHandler() */
    void setExceptionHandler(ExceptionHandler handler) noexcept override;

    /** @copydoc Executor::isThisThread() */
    [[nodiscard]] bool isThisThread() const noexcept override;

    /** @copydoc Executor::isRunning() */
    [[nodiscard]] bool isRunning() const noexcept override;

    /**
     * @brief Run every task that is due, including the tasks they post, and return when none is due.
     *
     * Delayed tasks that are not yet due do not run, and the virtual time does not change.
     *
     * @return The number of tasks that ran.
     */
    std::size_t processEvents();

    /**
     * @brief Advance the virtual time by @p step and run every task that becomes due on the way.
     *
     * Tasks posted by those tasks run too. While a delayed task runs, the virtual time is its due time, so a task it
     * posts with a delay is due relative to that time. When the call returns, the time is the end of the step. A
     * negative @p step is treated as zero.
     *
     * @param step How far to advance the virtual time.
     * @return The number of tasks that ran.
     */
    std::size_t processEvents(std::chrono::milliseconds step);

    /**
     * @brief Run due tasks until @p stopWhen is true.
     *
     * The predicate is evaluated before each task, and once more when no task is left. The virtual time does not change.
     *
     * @param stopWhen Return @c true to make this call return.
     * @return The number of tasks that ran.
     */
    std::size_t processEvents(StopPredicate stopWhen);

    /**
     * @brief Advance the virtual time by @p step, running due tasks, until @p stopWhen is true.
     *
     * When @p stopWhen ends the call, the virtual time stays where it was and does not jump to the end of the step.
     *
     * @param step How far to advance the virtual time.
     * @param stopWhen Return @c true to make this call return before the next task.
     * @return The number of tasks that ran.
     */
    std::size_t processEvents(std::chrono::milliseconds step, StopPredicate stopWhen);

    /**
     * @brief Make a running processEvents() return after the current task.
     *
     * Calling it while no processEvents() or other event processing runs does nothing.
     */
    void stopProcessEvents() noexcept;

private:
    /** @brief The limits of a test executor by default: both slow-task checks are off. */
    [[nodiscard]] static SlowTaskLimits disabledLimits() noexcept
    {
        SlowTaskLimits limits;
        limits.maxWaitInQueueTime = std::chrono::milliseconds::zero();
        limits.maxTaskExecutionTime = std::chrono::milliseconds::zero();
        return limits;
    }

    void discardQueuedTasks() noexcept override;
    [[nodiscard]] std::size_t processUntil(std::optional<std::chrono::milliseconds> step, StopPredicate* stopWhen);
    void advanceTo(std::chrono::milliseconds time) noexcept;
    void wakeUp() noexcept;
    void waitForWork();

    bool m_hasVirtualClock;
    std::atomic<std::int64_t> m_virtualMilliseconds{0};
    detail::TaskRunner m_runner;
    std::mutex m_mutex;
    std::condition_variable m_wakeUp;
    bool m_wakeUpRequested = false;
};

/**
 * @brief The factory of the test runtime: exactly one executor, on the thread that created the factory.
 *
 * The factory creates its TestExecutor when it is constructed. Executor::thisThread() on that thread returns it. On any
 * other thread it is a contract violation, so that a test cannot start a real thread behind the test runtime's back
 * (AS-RT-009). Code that owns threads takes an injectable executor.
 *
 * @see Test, TestExecutor
 */
class TestExecutorFactory final : public ExecutorFactory
{
public:
    /** @brief Create the factory, and its executor, on the calling thread. */
    TestExecutorFactory();

    /**
     * @brief Return the one executor.
     *
     * Aborts when called from a thread other than the one that created the factory.
     *
     * @return The test executor.
     */
    [[nodiscard]] std::shared_ptr<Executor> makeExecutor() override;

    /**
     * @brief Get the one executor without the thread check.
     *
     * @return The test executor.
     */
    [[nodiscard]] const std::shared_ptr<TestExecutor>& executor() const noexcept;

private:
    std::thread::id m_testThread;
    std::shared_ptr<TestExecutor> m_executor;
};

/**
 * @brief Get the test executor of the calling thread.
 *
 * It is a contract violation when the calling thread's executor is not a TestExecutor, which happens when the test
 * runtime is not initialized (use the fixture Test).
 *
 * @return The executor returned by Executor::thisThread().
 */
[[nodiscard]] TestExecutor& testExecutor();

/** @brief Run due tasks on the calling thread's TestExecutor. @see TestExecutor::processEvents() */
std::size_t processEvents();

/** @brief Advance the virtual time and run due tasks on the calling thread's TestExecutor. @see TestExecutor::processEvents() */
std::size_t processEvents(std::chrono::milliseconds step);

/** @brief Run due tasks until @p stopWhen is true. @see TestExecutor::processEvents() */
std::size_t processEvents(TestExecutor::StopPredicate stopWhen);

/** @brief Advance the virtual time until @p stopWhen is true. @see TestExecutor::processEvents() */
std::size_t processEvents(std::chrono::milliseconds step, TestExecutor::StopPredicate stopWhen);

/** @brief Make a running processEvents() of the calling thread's TestExecutor return. @see TestExecutor::stopProcessEvents() */
void stopProcessEvents();

} // namespace as::testing
