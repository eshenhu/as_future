// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/task_queue.h"
#include "as/slow_task_limits.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace as::detail {

/**
 * @brief The due time of a delayed task, saturating the way post() does.
 *
 * A negative @p delay becomes zero. A sum that does not fit in @c std::chrono::milliseconds becomes the largest
 * representable value.
 *
 * @param now The time the delay is measured from.
 * @param delay The delay.
 * @return The due time.
 */
[[nodiscard]] std::chrono::milliseconds dueTime(std::chrono::milliseconds now, std::chrono::milliseconds delay) noexcept;

/**
 * @brief The executor semantics that every executor shares, on top of the shared TaskQueue.
 *
 * This class turns delays into due times, tracks which thread runs the executor, records stop requests, runs due
 * tasks, handles their exceptions, and measures slow-task warnings against @ref SlowTaskLimits. A concrete executor
 * adds only its wait strategy and, if it needs one, a custom clock: it drives run() as
 *
 * @code{.cpp}
 * const TaskRunner::Running running{m_runner};
 * while (!m_runner.stopRequested()) {
 *     if (!m_runner.runNextDue(now())) {
 *         waitUntil(m_runner.nextDueTime()); // also woken by post() and stop()
 *     }
 * }
 * return m_runner.exitCode();
 * @endcode
 *
 * @par Thread-safety
 * post(), stop(), setExceptionHandler(), isThisThread() and nextDueTime() are thread-safe. The other members must only be called from the
 * thread that drives the executor.
 */
class TaskRunner
{
public:
    using Task = TaskQueue::Task;
    using ExceptionHandler = MoveOnlyFunction<void(const std::exception_ptr&)>;

    /**
     * @brief Clock used for @ref now() and for measuring task execution time.
     *
     * The default is @c std::chrono::steady_clock truncated to milliseconds. Tests inject a fake clock so that
     * slow-task warnings can be exercised without sleeping.
     */
    using Clock = std::function<std::chrono::milliseconds()>;

    /**
     * @brief Marks the calling thread as the one running the executor, for the lifetime of the object.
     *
     * Constructing it clears an earlier stop request.
     */
    class Running
    {
    public:
        explicit Running(TaskRunner& runner);
        ~Running();

        Running(const Running&) = delete;
        Running& operator=(const Running&) = delete;
        Running(Running&&) = delete;
        Running& operator=(Running&&) = delete;

    private:
        TaskRunner& m_runner;
    };

    /**
     * @brief Create a task runner with the given slow-task limits and clock.
     *
     * @param limits The immutable slow-task thresholds. Defaults are 2 seconds each; 0 disables a check.
     * @param clock The clock for now() and execution-time measurement. An empty clock uses steady_clock.
     */
    explicit TaskRunner(SlowTaskLimits limits = {}, Clock clock = {});

    /**
     * @brief Get the current time of this runner's clock.
     *
     * @return The current time.
     */
    [[nodiscard]] std::chrono::milliseconds now() const;

    /**
     * @brief Queue a task that is due at @p now plus @p delay.
     *
     * A negative @p delay is truncated to zero, and a due time that does not fit saturates to the largest value.
     *
     * @param now The current executor time.
     * @param delay The delay of the task.
     * @param task The task.
     * @return The sequence number of the queued task. drop() removes that one task.
     */
    [[nodiscard]] std::uint64_t post(std::chrono::milliseconds now, std::chrono::milliseconds delay, Task task);

    /**
     * @brief Drop one queued task that has not started running.
     *
     * Only a timer uses this, for its single pending arm. Public post stays uncancellable: nothing hands this sequence
     * to a caller. A sequence that is not queued is ignored.
     *
     * @param sequence The value post() returned for the task.
     */
    void drop(std::uint64_t sequence) noexcept;

    /**
     * @brief Request the running executor to stop after the current task.
     *
     * Stopping a runner that is not running is a no-op.
     *
     * @param exitCode The value exitCode() returns afterwards.
     */
    void stop(int exitCode) noexcept;

    /**
     * @brief Replace the handler that receives the exceptions thrown by tasks.
     *
     * The default handler re-throws. Calling this while a Running object exists, or with an empty handler, is a
     * contract violation.
     *
     * @param handler The new exception handler.
     */
    void setExceptionHandler(ExceptionHandler handler);

    /**
     * @brief Check whether the caller is the thread that runs the executor.
     *
     * @return @c true only while a Running object exists, on the thread that created it.
     */
    [[nodiscard]] bool isThisThread() const noexcept;

    /**
     * @brief Check whether a Running object exists, on any thread.
     *
     * @return @c true only while a Running object exists.
     */
    [[nodiscard]] bool isRunning() const noexcept;

    /**
     * @brief Get the due time of the earliest queued task.
     *
     * @return The due time, or @c std::nullopt if no task is queued.
     */
    [[nodiscard]] std::optional<std::chrono::milliseconds> nextDueTime() const;

    /**
     * @brief Check whether stop() was called since the current Running object was created.
     *
     * @return @c true if the executor has to stop.
     */
    [[nodiscard]] bool stopRequested() const noexcept;

    /**
     * @brief Get the exit code of the last stop().
     *
     * @return The exit code.
     */
    [[nodiscard]] int exitCode() const noexcept;

    /**
     * @brief Run the earliest task if it is due at @p now.
     *
     * An exception thrown by the task is logged and passed to the exception handler. If the handler throws, the queue
     * is discarded and the handler's exception propagates out of this call. Queue wait and execution time are measured
     * against the slow-task limits; overruns are logged at Warn under @c ASFT.
     *
     * @param now The current executor time.
     * @return @c true if a task ran.
     */
    [[nodiscard]] bool runNextDue(std::chrono::milliseconds now);

    /**
     * @brief Run, on the calling thread, the tasks that were posted before the call and are due at @p now.
     *
     * The executor counts as running for the duration of the call, and a stop() ends it after the current task.
     * Exceptions and slow-task warnings are handled as by runNextDue().
     *
     * @param now The current executor time.
     * @return @c true if at least one task ran.
     */
    [[nodiscard]] bool poll(std::chrono::milliseconds now);

    /**
     * @brief Run the tasks that were posted before the call and are due at @p now, inside a running scope.
     *
     * This is poll() without its Running object, for an executor whose poll() also processes events of its own (the
     * asio handlers of AsioExecutor) under the same Running object. Calling it while no Running object exists on the
     * calling thread is a contract violation.
     *
     * @param now The current executor time.
     * @return @c true if at least one task ran.
     */
    [[nodiscard]] bool runPostedAndDue(std::chrono::milliseconds now);

    /**
     * @brief Log an exception thrown on the executor's thread and pass it to the exception handler.
     *
     * runNextDue() calls this for a throwing task. An executor calls it for exceptions from events of its own, so that
     * they are handled exactly like task exceptions: if the handler throws, the queue is discarded and the handler's
     * exception propagates out of this call.
     *
     * @param error The exception.
     */
    void handleException(const std::exception_ptr& error);

    /**
     * @brief Destroy every queued task.
     *
     * The tasks are destroyed on the calling thread, after the queue's lock is released.
     */
    void discardQueued() noexcept;

private:
    [[nodiscard]] bool runNextDuePushedBefore(std::chrono::milliseconds now, std::uint64_t pushedBefore);
    void runTask(Task& task, std::chrono::milliseconds due, std::chrono::milliseconds now);

    SlowTaskLimits m_limits;
    Clock m_clock;
    TaskQueue m_queue;
    std::mutex m_handlerMutex;
    ExceptionHandler m_exceptionHandler = [](const std::exception_ptr& error) { std::rethrow_exception(error); };
    std::atomic<std::thread::id> m_runningThread;
    std::atomic<bool> m_stopRequested{false};
    std::atomic<int> m_exitCode{0};
};

} // namespace as::detail
