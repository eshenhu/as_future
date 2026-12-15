// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/task_runner.h"
#include "as/executor.h"
#include "as/executor_factory.h"
#include "as/slow_task_limits.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

namespace as {

/**
 * @brief The std-only executor.
 *
 * This executor needs nothing but the standard library: run() waits on a condition variable for the next task to
 * become due, and post() and stop() wake it up. Its clock is @c std::chrono::steady_clock unless a test injects
 * another. Slow-task warnings use the immutable @ref SlowTaskLimits given at construction.
 *
 * @par Thread-safety
 * All members except run() and poll() are thread-safe, as for every Executor.
 *
 * @code{.cpp}
 * auto loop = std::make_shared<as::EventLoop>();
 * std::jthread producer{[loop] { loop->post([loop] { loop->stop(); }); }};
 * const int exitCode = loop->run(); // returns 0 once the producer's task ran
 * @endcode
 *
 * @see Executor, SlowTaskLimits
 */
class EventLoop final : public Executor
{
public:
    /** @brief Clock used for now() and for measuring task execution time. Defaults to steady_clock. */
    using Clock = detail::TaskRunner::Clock;

    /**
     * @brief Create an event loop with an empty queue.
     *
     * The loop is not running: posted tasks are kept until run() or poll() is called. @p limits are the immutable
     * slow-task thresholds (defaults 2 seconds each; 0 disables a check).
     *
     * @param limits The slow-task thresholds for this executor.
     */
    explicit EventLoop(SlowTaskLimits limits = {});

    /**
     * @brief Create an event loop with a custom clock.
     *
     * @p clock is used for now() and for measuring task execution time, so tests can advance time without sleeping.
     *
     * @param limits The slow-task thresholds for this executor.
     * @param clock The clock. An empty clock uses steady_clock.
     */
    EventLoop(SlowTaskLimits limits, Clock clock);

    /**
     * @brief Destroy the event loop and the tasks that are still queued.
     *
     * The event loop must not be destroyed while run() or poll() executes.
     */
    ~EventLoop() override = default;

    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;
    EventLoop(EventLoop&&) = delete;
    EventLoop& operator=(EventLoop&&) = delete;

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

    /**
     * @brief Get the current time of the event loop.
     *
     * This method returns the time of the loop's clock (steady_clock by default), truncated to milliseconds.
     *
     * @note A client must not interpret the returned value as system time.
     * @return The current time of the event loop.
     */
    [[nodiscard]] std::chrono::milliseconds now() const noexcept override;

    /** @copydoc Executor::setExceptionHandler() */
    void setExceptionHandler(ExceptionHandler handler) noexcept override;

    /** @copydoc Executor::isThisThread() */
    [[nodiscard]] bool isThisThread() const noexcept override;

    /** @copydoc Executor::isRunning() */
    [[nodiscard]] bool isRunning() const noexcept override;

private:
    void discardQueuedTasks() noexcept override;
    void wakeUp() noexcept;
    void waitForWork();

    detail::TaskRunner m_runner;
    std::mutex m_mutex;
    std::condition_variable m_wakeUp;
    bool m_wakeUpRequested = false;
};

/**
 * @brief Creates an EventLoop for each thread.
 *
 * This is the std-only ExecutorFactory. A build selects it as the default with
 * @c --//executor:default_factory=//executor:event_loop (see createDefaultExecutorFactory()). Every executor it creates receives the @ref
 * SlowTaskLimits given to this factory.
 *
 * @par Thread-safety
 * makeExecutor() is thread-safe: each call returns a new EventLoop.
 *
 * @see EventLoop, ExecutorFactory, Runtime, SlowTaskLimits
 */
class EventLoopFactory final : public ExecutorFactory
{
public:
    /**
     * @brief Create a factory that builds EventLoops with the given slow-task limits.
     *
     * @param limits The limits passed to every EventLoop this factory creates.
     */
    explicit EventLoopFactory(SlowTaskLimits limits = {});

    /**
     * @brief Create a factory with custom limits and an injectable clock for tests.
     *
     * @param limits The limits passed to every EventLoop this factory creates.
     * @param clock The clock passed to every EventLoop. An empty clock uses steady_clock.
     */
    EventLoopFactory(SlowTaskLimits limits, EventLoop::Clock clock);

    /**
     * @brief Create an EventLoop for the calling thread.
     *
     * @return A new EventLoop that is not running, with this factory's slow-task limits.
     */
    [[nodiscard]] std::shared_ptr<Executor> makeExecutor() override;

private:
    SlowTaskLimits m_limits;
    EventLoop::Clock m_clock;
};

} // namespace as
