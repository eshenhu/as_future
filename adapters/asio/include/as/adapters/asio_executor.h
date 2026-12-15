// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/task_runner.h"
#include "as/executor.h"
#include "as/executor_factory.h"
#include "as/signal_capable.h"
#include "as/slow_task_limits.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>

namespace as {

/**
 * @brief The default executor, on a standalone asio @c io_context.
 *
 * This executor keeps its tasks in the same queue as every other executor and uses asio only to wait: run() blocks in
 * the @c io_context until the next task is due, and post() and stop() wake it up with an asio handler. Its clock is
 * @c std::chrono::steady_clock unless a test injects another. Slow-task warnings use the immutable @ref SlowTaskLimits
 * given at construction.
 *
 * Code that needs asio itself, for example sockets, uses the context returned by ioContext(). Its handlers run on the
 * executor's thread while run() or poll() executes, between tasks, and count as running for isThisThread(). An exception
 * thrown by a handler is logged and passed to the exception handler, exactly like an exception thrown by a task.
 *
 * A Context binds to this executor only because it runs every task on one thread (AS-CX-029): the executor owns its
 * @c io_context and drives it only from run() and poll(). Running the @c io_context from other threads is a contract
 * violation.
 *
 * This is the only executor that implements SignalCapable. setSignalHandlers() turns the POSIX signals @c SIGINT and
 * @c SIGTERM, the operating-system mechanism, into tasks of this executor (AS-PS-002). That is not an @c as::Signal.
 *
 * @par Thread-safety
 * All members except run(), poll() and setSignalHandlers() are thread-safe, as for every Executor.
 * setSignalHandlers() follows AS-PS-005.
 *
 * @code{.cpp}
 * as::AsioExecutor executor;
 * asio::steady_timer timer{executor.ioContext(), std::chrono::seconds{1}};
 * timer.async_wait([&executor](const std::error_code&) { executor.stop(); });
 * const int exitCode = executor.run(); // returns 0 after about a second
 * @endcode
 *
 * @see Executor, AsioExecutorFactory, SlowTaskLimits
 */
class AsioExecutor final : public Executor, public SignalCapable
{
public:
    /** @brief Clock used for now() and for measuring task execution time. Defaults to steady_clock. */
    using Clock = detail::TaskRunner::Clock;

    /**
     * @brief Create an asio executor with an empty queue.
     *
     * The executor is not running: posted tasks are kept until run() or poll() is called. @p limits are the immutable
     * slow-task thresholds (defaults 2 seconds each; 0 disables a check).
     *
     * @param limits The slow-task thresholds for this executor.
     */
    explicit AsioExecutor(SlowTaskLimits limits = {});

    /**
     * @brief Create an asio executor with a custom clock.
     *
     * @p clock is used for now() and for measuring task execution time, so tests can advance time without sleeping.
     *
     * @param limits The slow-task thresholds for this executor.
     * @param clock The clock. An empty clock uses steady_clock.
     */
    AsioExecutor(SlowTaskLimits limits, Clock clock);

    /**
     * @brief Destroy the executor, the tasks that are still queued and the pending asio handlers.
     *
     * The executor must not be destroyed while run() or poll() executes.
     */
    ~AsioExecutor() override;

    AsioExecutor(const AsioExecutor&) = delete;
    AsioExecutor& operator=(const AsioExecutor&) = delete;
    AsioExecutor(AsioExecutor&&) = delete;
    AsioExecutor& operator=(AsioExecutor&&) = delete;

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

    /**
     * @brief Process the tasks that are due and the ready asio handlers, without blocking.
     *
     * This method first runs the tasks as Executor::poll() describes, then the asio handlers of ioContext() that are
     * ready, until none is left or stop() was called. Handlers that the ready ones post are ready too, as for
     * @c asio::io_context::poll().
     *
     * @note This function is not thread-safe.
     * @return @c true if at least one task or asio handler ran.
     */
    [[nodiscard]] bool poll() override;

    /**
     * @brief Get the current time of the executor.
     *
     * This method returns the time of the executor's clock (steady_clock by default), truncated to milliseconds.
     *
     * @note A client must not interpret the returned value as system time.
     * @return The current time of the executor.
     */
    [[nodiscard]] std::chrono::milliseconds now() const noexcept override;

    /** @copydoc Executor::setExceptionHandler() */
    void setExceptionHandler(ExceptionHandler handler) noexcept override;

    /** @copydoc Executor::isThisThread() */
    [[nodiscard]] bool isThisThread() const noexcept override;

    /** @copydoc Executor::isRunning() */
    [[nodiscard]] bool isRunning() const noexcept override;

    /**
     * @brief Replace the POSIX signal handlers of this executor.
     *
     * Implements SignalCapable::setSignalHandlers() with an asio @c signal_set. A handler runs as a task of this
     * executor, so it counts as running on the executor's thread for isThisThread(). An empty map restores the
     * disposition that each POSIX signal had before the first call.
     *
     * @param handlers The handler for each POSIX signal. An empty handler is a contract violation.
     */
    void setSignalHandlers(Handlers handlers) override;

    /**
     * @brief Get the asio context that the executor waits on.
     *
     * This method gives code that needs asio, for example sockets or timers, the context whose handlers run on this
     * executor's thread. The context belongs to the executor and lives as long as it.
     *
     * Calling @c stop(), @c run() or @c poll() on the returned context is a contract violation that is not detected; use
     * the members of this executor instead.
     *
     * @return The asio context of this executor.
     */
    [[nodiscard]] asio::io_context& ioContext() noexcept;

private:
    void discardQueuedTasks() noexcept override;
    void wakeUp() noexcept;
    void waitForWork();
    [[nodiscard]] bool pollHandlers();

    struct SignalState;
    void armSignalWait();

    detail::TaskRunner m_runner;
    asio::io_context m_ioContext{1};
    asio::executor_work_guard<asio::io_context::executor_type> m_keepWaiting;
    std::atomic<bool> m_wakeUpPending{false};
    std::uint64_t m_wakeUpsRun = 0;         ///< Changed by the wake-up handler only, so on the running thread only.
    std::unique_ptr<SignalState> m_signals; ///< Declared after m_ioContext: it is destroyed first.
};

/**
 * @brief Creates an AsioExecutor for each thread.
 *
 * This is the default ExecutorFactory: the @c label_flag @c //executor:default_factory selects it unless a build
 * overrides the flag (see createDefaultExecutorFactory()). Every executor it creates receives the @ref SlowTaskLimits
 * given to this factory.
 *
 * @par Thread-safety
 * makeExecutor() is thread-safe: each call returns a new AsioExecutor.
 *
 * @see AsioExecutor, ExecutorFactory, Runtime, SlowTaskLimits
 */
class AsioExecutorFactory final : public ExecutorFactory
{
public:
    /**
     * @brief Create a factory that builds AsioExecutors with the given slow-task limits.
     *
     * @param limits The limits passed to every AsioExecutor this factory creates.
     */
    explicit AsioExecutorFactory(SlowTaskLimits limits = {});

    /**
     * @brief Create a factory with custom limits and an injectable clock for tests.
     *
     * @param limits The limits passed to every AsioExecutor this factory creates.
     * @param clock The clock passed to every AsioExecutor. An empty clock uses steady_clock.
     */
    AsioExecutorFactory(SlowTaskLimits limits, AsioExecutor::Clock clock);

    /**
     * @brief Create an AsioExecutor for the calling thread.
     *
     * @return A new AsioExecutor that is not running, with this factory's slow-task limits.
     */
    [[nodiscard]] std::shared_ptr<Executor> makeExecutor() override;

private:
    SlowTaskLimits m_limits;
    AsioExecutor::Clock m_clock;
};

} // namespace as
