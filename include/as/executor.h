// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/function.h"
#include "as/timer.h"

#include <chrono>
#include <exception>
#include <memory>
#include <utility>

namespace as {

class Thread;

/**
 * @brief A single-threaded event loop that runs posted tasks sequentially on one thread.
 *
 * An executor runs the tasks posted to it, and the timers created with makeTimer(), sequentially on the thread that
 * drives it with run() or poll(). Immediate tasks run in the order in which they were posted. A delayed task runs no
 * earlier than `now() + delay`, and tasks with the same due time run in the order in which they were posted.
 *
 * @c as::Timer is part of the contract. Stopping or destroying a timer drops its pending run; a task passed to post()
 * cannot be cancelled. The contract has no I/O watches. POSIX signals are not part of it either: they belong to the
 * optional SignalCapable interface, and a POSIX signal is the operating-system mechanism, not an @c as::Signal.
 *
 * @par Thread-safety
 * All members except run() and poll() are thread-safe.
 *
 * @code{.cpp}
 * as::EventLoop loop;
 * loop.post([] { std::puts("first"); });
 * loop.post(std::chrono::milliseconds{10}, [&loop] { loop.stop(3); });
 * const int exitCode = loop.run(); // prints "first", returns 3 after about 10 ms
 * @endcode
 */
class Executor
{
public:
    /** @brief A unit of work posted to an executor. Move-only, so it may own move-only captures. */
    using Task = MoveOnlyFunction<void()>;

    /** @brief The delay of a delayed task. */
    using Delay = std::chrono::milliseconds;

    /** @brief Receives the exception thrown by a task. Move-only, so it may own move-only captures. */
    using ExceptionHandler = MoveOnlyFunction<void(const std::exception_ptr&)>;

    virtual ~Executor() = default;

    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;
    Executor(Executor&&) = delete;
    Executor& operator=(Executor&&) = delete;

    /**
     * @brief Get the executor of the calling thread.
     *
     * This method returns the executor that the current runtime generation created for the calling thread, and
     * creates it with the generation's ExecutorFactory on the first call. Repeated calls on one thread, in one
     * generation, return the same executor; different threads get different executors. After Runtime::terminate()
     * and a new Runtime::initialize(), the calling thread gets a new executor: executors of an earlier generation are
     * never handed out again.
     *
     * If no generation is active, because Runtime::initialize() was never called or Runtime::terminate() ended the
     * last one, this method starts a generation with the default factory, selected at build time by the
     * @c label_flag @c //executor:default_factory. A program that calls this method must depend on that flag.
     *
     * A factory that returns a null executor is a contract violation.
     *
     * @return The executor of the calling thread. The reference is to storage of the calling thread, valid until the
     *         thread exits; Runtime::terminate() on this thread and the first call in a new generation replace what it
     *         refers to. Copy the pointer to keep the executor.
     * @see Runtime, ExecutorFactory, Timer
     */
    [[nodiscard]] static const std::shared_ptr<Executor>& thisThread() noexcept;

    /**
     * @brief Get the executor of the main thread of the current generation.
     *
     * The main thread of a generation is the first thread that calls this method in that generation.
     * Runtime::initialize() calls it, so the initializing thread is the main thread, and mainThread() on that thread
     * returns the same object as thisThread(). In a generation that started implicitly, no thread is bound until the
     * first call, so another thread that calls it first becomes the main thread. Every later call, from any thread,
     * returns the same executor. Under the test runtime it is the executor of the test thread, and no executor is
     * created on another thread.
     *
     * If no generation is active, this method starts one with the default factory, as thisThread() does, and binds the
     * calling thread. It never aborts for that reason. Runtime::terminate() ends the binding with the generation, and
     * an executor of an earlier generation is never returned.
     *
     * @par Thread-safety
     * May be called from any thread, concurrently with thisThread() and with Runtime::terminate().
     *
     * @return The executor of the main thread. The reference is to storage of the calling thread, valid until the
     *         thread exits; the first call in a new generation replaces what it refers to. Copy the pointer to keep
     *         the executor.
     * @see thisThread(), Runtime
     */
    [[nodiscard]] static const std::shared_ptr<Executor>& mainThread() noexcept;

    /**
     * @brief Create a timer bound to this executor.
     *
     * This method returns the timer's only owner. The timer is not armed: nothing is queued until Timer::start() is
     * called. @p task is a move-only function of no arguments returning @c bool, so it can own move-only captures. A
     * negative @p interval becomes zero and is logged at Warn under the @c ASFT log context.
     *
     * This method may be called from any thread. The timer it returns is used from the thread that created it, which
     * is the thread that drives this executor.
     *
     * @param interval The interval the timer keeps. A negative value becomes zero.
     * @param task The task the timer runs. Returning @c false runs it once. Returning @c true arms it again at the due
     *        time of that run plus the interval.
     * @return The timer. The caller owns it; this executor does not destroy it.
     * @see Timer
     */
    [[nodiscard]] virtual std::unique_ptr<Timer> makeTimer(Timer::Interval interval, Timer::Task task) = 0;

    /**
     * @brief Post a task to the executor.
     *
     * This method enqueues @p task to be executed as soon as possible on the executor's thread, and returns without
     * running it. It may be called at any time, from any thread, also while the executor is not running: the task is
     * then kept until run() or poll() processes events again.
     *
     * @param task The task to run.
     */
    virtual void post(Task task) noexcept = 0;

    /**
     * @brief Post a delayed task to the executor.
     *
     * This method enqueues @p task to be executed no earlier than `now() + delay` on the executor's thread. A negative
     * @p delay is truncated to zero. A delay so large that the due time does not fit in a @c Delay saturates, so the
     * task is never due.
     *
     * @param delay The minimum time to wait before the task runs.
     * @param task The task to run.
     */
    virtual void post(Delay delay, Task task) noexcept = 0;

    /**
     * @brief Run the event loop.
     *
     * This method processes tasks on the calling thread until stop() is called, and only then returns. Tasks that are
     * still queued are kept for the next run() or poll().
     *
     * An exception thrown by a task is logged and passed to the exception handler (see setExceptionHandler()). If the
     * handler throws, all queued tasks are discarded and this method re-throws the handler's exception; with the
     * default handler, that is the task's exception. The executor can then be restarted with run() or poll().
     *
     * Calling run() or poll() from inside a task of the same executor is a contract violation.
     *
     * @note This function is not thread-safe.
     * @return The exit code passed to stop().
     */
    [[nodiscard]] virtual int run() = 0;

    /**
     * @brief Stop the event loop with exit code 0.
     *
     * Equivalent to `stop(0)`.
     */
    virtual void stop() noexcept = 0;

    /**
     * @brief Stop the event loop.
     *
     * This method makes run() return @p exitCode after the task that is currently executing has completed. Queued
     * tasks are never discarded: they run when run() or poll() processes events again. It may be called from a task or
     * from another thread.
     *
     * Stopping an executor that is not running is a no-op.
     *
     * @param exitCode The value run() returns.
     */
    virtual void stop(int exitCode) noexcept = 0;

    /**
     * @brief Process the tasks that are due, without blocking.
     *
     * This method runs, on the calling thread, the tasks that were posted before the call and are due at the time of
     * the call, then returns. It does not wait for delayed tasks that are not yet due. For its duration the executor
     * counts as running, exactly as during run(): isThisThread() is @c true on the polling thread, and stop() makes it
     * return after the current task.
     *
     * Exceptions are handled exactly as by run(): an exception thrown by a task goes to the exception handler, and if
     * the handler throws, all queued tasks are discarded and this method re-throws the handler's exception.
     *
     * Calling run() or poll() from inside a task of the same executor is a contract violation.
     *
     * @note This function is not thread-safe.
     * @return @c true if at least one task ran.
     */
    [[nodiscard]] virtual bool poll() = 0;

    /**
     * @brief Get the current time of the executor.
     *
     * This method returns the time since an unspecified epoch on the executor's own clock, the clock that delayed tasks
     * are scheduled with (`now() + delay`). Successive calls never return a smaller value.
     *
     * @note A client must not interpret the returned value as system time.
     * @return The current time of the executor.
     */
    [[nodiscard]] virtual std::chrono::milliseconds now() const noexcept = 0;

    /**
     * @brief Set the handler that receives the exceptions thrown by tasks.
     *
     * This method replaces the exception handler. When a task that run() or poll() executes throws, the exception is
     * logged at level Error under the @c ASFT log context, and then passed to the handler, on the executor's thread:
     * - If the handler returns, the exception is considered handled and the executor processes the next task.
     * - If the handler throws, the executor stops, all queued tasks (immediate and delayed) are discarded, and the
     *   run() or poll() call that executed the task re-throws the handler's exception. A later run() or poll() starts
     *   with an empty queue and executes the tasks posted afterwards.
     *
     * The default handler re-throws the exception, so by default run() and poll() re-throw it with an empty queue.
     *
     * Calling this method while the executor is running, through run() or poll(), is a contract violation. Passing an
     * empty handler is a contract violation.
     *
     * @param handler The new exception handler.
     */
    virtual void setExceptionHandler(ExceptionHandler handler) noexcept = 0;

    /**
     * @brief Check whether the caller runs on the executor's thread.
     *
     * @return @c true only while the executor is running, through run() or poll(), and the caller is the thread that
     *         runs it. @c false otherwise, also before run(), after stop() and after poll() returned.
     */
    [[nodiscard]] virtual bool isThisThread() const noexcept = 0;

    /**
     * @brief Check whether the executor is running.
     *
     * This method may be called from any thread. It tells "the executor is not running" apart from "the caller is not
     * on the executor's thread", which isThisThread() cannot.
     *
     * @return @c true only while run() or poll() executes, on any thread. @c false otherwise. Whenever isThisThread()
     *         is @c true, this method is @c true as well.
     */
    [[nodiscard]] virtual bool isRunning() const noexcept = 0;

    /**
     * @brief Delete an object after the current task.
     *
     * This method sets @p ptr to null at once, and releases the object it owned from a task posted to this executor,
     * so the object is destroyed after the current task returns.
     *
     * @param ptr The pointer to release. It is null when the call returns.
     */
    template<typename T>
    void deleteLater(std::shared_ptr<T>& ptr) noexcept
    {
        post([doomed = std::move(ptr)] {});
    }

    /**
     * @brief Delete an object after the current task.
     *
     * This method sets @p ptr to null at once, and destroys the object it owned from a task posted to this executor,
     * after the current task returns.
     *
     * @param ptr The pointer to release. It is null when the call returns.
     */
    template<typename T, typename Deleter>
    void deleteLater(std::unique_ptr<T, Deleter>& ptr) noexcept
    {
        post([doomed = std::move(ptr)] {});
    }

protected:
    Executor() = default;

private:
    friend class Thread;

    /**
     * @brief Destroy every queued task, immediate and delayed.
     *
     * Thread calls this on its worker after a join stopped the executor, so that the delayed tasks the join drops, and
     * their captures, are destroyed at once instead of with the executor (AS-TH-005). It is not part of the public
     * contract. The default does nothing, so an executor that does not override it destroys those tasks with itself.
     */
    virtual void discardQueuedTasks() noexcept {}
};

} // namespace as
