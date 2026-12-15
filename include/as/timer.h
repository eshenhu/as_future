// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/timer.h"
#include "as/function.h"

#include <chrono>
#include <cstdint>
#include <memory>

namespace as {

/**
 * @brief A single-owner task bound to one executor.
 *
 * A timer runs its task on the executor it was created for, once or at a fixed interval until it is stopped.
 * Constructing it queues nothing, so the timer stays idle until start(). The caller owns the timer through the
 * @c unique_ptr returned by construct() or by Executor::makeTimer(); the executor does not destroy it. The timer is
 * neither copyable nor movable. makeTimeout() and expiresIn() fulfill a future; they are not a Timer.
 *
 * @par Thread-safety
 * The caller creates the timer on the thread that drives its executor. start(), stop(), setInterval(), setTask(),
 * interval(), isRunning(), remainingTime(), and the destructor abort when called from any other thread. Calling them
 * on the creating thread before the executor is running does not abort. Destroying the timer from inside its task
 * aborts, including after that task has called start() or stop().
 *
 * @code{.cpp}
 * const auto executor = as::Executor::thisThread();
 * auto timer = executor->makeTimer(std::chrono::milliseconds{10}, [&executor] {
 *     executor->stop();
 *     return false;
 * });
 * timer->start();
 * const int exitCode = executor->run(); // returns 0 once the task has run
 * @endcode
 *
 * @see Executor::makeTimer
 */
class Timer
{
    struct State;

    /// Only Timer can create one, so callers outside the class cannot construct a Timer.
    struct Key
    {
        explicit Key() = default;
    };

public:
    /**
     * @brief A move-only task of no arguments.
     *
     * @c false runs once and @c true runs again, unless the last in-task start() or stop() says otherwise.
     */
    using Task = MoveOnlyFunction<bool()>;

    /** @brief The interval a timer keeps. */
    using Interval = std::chrono::milliseconds;

    /**
     * @brief Create a timer on the calling thread's executor.
     *
     * This method is @c Executor::thisThread()->makeTimer(interval, task). It returns the same kind of timer as
     * makeTimer(), and it queues nothing.
     *
     * @param interval The interval the timer keeps. A negative value becomes zero and is logged at Warn under the
     *        @c ASFT log context.
     * @param task The task the timer runs. Returning @c false runs it once, unless that run ends on start(). Returning
     *        @c true arms it again at the due time of that run plus the interval, unless that run ends on stop().
     * @return The timer's only owner.
     * @see Executor::makeTimer, Executor::thisThread
     */
    [[nodiscard]] static std::unique_ptr<Timer> construct(Interval interval, Task task);

    /**
     * @brief Destroy the timer.
     *
     * Destroying a timer that has not yet run drops its pending arm, so the task is not invoked and its captures are
     * released. A delayed post scheduled separately still runs. Destroying the timer from inside its task aborts,
     * including when that task has already called start() or stop(). Destroying it from any thread but the one that
     * created it aborts as well.
     */
    ~Timer();

    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    Timer(Timer&&) = delete;
    Timer& operator=(Timer&&) = delete;

    /**
     * @brief Read the interval that is in force.
     *
     * This method returns the interval stored for the timer. A negative interval given at construction, or to
     * setInterval() while the timer is stopped, is stored as zero. Calling this from any thread but the one that
     * created the timer aborts.
     *
     * @return The interval in force.
     */
    [[nodiscard]] Interval interval() const noexcept;

    /**
     * @brief Change the interval while the timer is stopped.
     *
     * While the timer is stopped, this method stores @p interval. interval() reads that value back, and the next
     * start() arms it. The call does not arm the timer. A negative interval becomes zero and is logged at Warn under
     * the @c ASFT log context. Calling this on a running timer logs at Error through @c as::check under the @c ASFT
     * log context and leaves the interval unchanged. A negative interval passed to that call is not truncated and is
     * not stored. Calling this from any thread but the one that created the timer aborts.
     *
     * @param interval The interval the next start() arms. A negative value becomes zero when the timer is stopped.
     */
    void setInterval(Interval interval) noexcept;

    /**
     * @brief Replace the task while the timer is stopped.
     *
     * While the timer is stopped and its task is not executing, this method destroys the previous task before it
     * returns, so that task's captures are released, and the next run invokes @p task. The call does not arm the
     * timer. When the executing task has called stop() and then this method, that task and its captures stay alive
     * until that call returns, including when it throws, and the next run invokes @p task. Calling this on a running
     * timer logs at Error through @c as::check under the @c ASFT log context and leaves the armed task in place. The
     * task passed to that call is destroyed when the call returns. Calling this from any thread but the one that
     * created the timer aborts.
     *
     * @param task The task the next run invokes. Returning @c false runs it once, unless that run ends on start().
     *        Returning @c true arms it again, unless that run ends on stop().
     */
    void setTask(Task task) noexcept;

    /**
     * @brief Report whether the timer is running.
     *
     * This method is @c false after construction and after stop(). start() makes it @c true before it returns,
     * including when the task calls start(). stop() makes it @c false before it returns, including when the task calls
     * stop(). It stays @c true when a task returns @c true and does not end on stop(), and when the last in-task call
     * was start(). It is @c false after a task that returns @c false and does not end on start(), and after a task
     * whose last in-task call was stop(). A task that throws leaves it @c false as well, including when that task called
     * start() before throwing, and that arm is not rescheduled. A pending arm discarded with the queue, because the
     * exception handler throws or because a @c Thread is joined, also leaves it @c false. Calling this from any thread
     * but the one that created the timer aborts.
     *
     * @return @c true while the timer is running.
     */
    [[nodiscard]] bool isRunning() const noexcept;

    /**
     * @brief Arm the timer.
     *
     * From outside the task, this method queues one run at `now() + interval` on the executor clock and makes
     * isRunning() @c true. It does not run the task. Calling it on a timer that is already running drops the previous
     * arm first, so only the new due time is pending and isRunning() stays @c true.
     *
     * From inside the task, this method makes isRunning() @c true before it returns. It does not run the task again,
     * and it does not arm at now(). After the task returns, when this was the last in-task start() or stop(), one arm
     * is due at the due time of the run that just fired plus the interval, even if the task returns @c false. The task
     * is not re-entered on that same turn, including when the due time is already due. Several start() and stop()
     * calls inside one task still leave a single pending arm, or none.
     *
     * A task that returns @c false and does not end on start() runs once, on the executor's thread, when a later run()
     * or poll() reaches that due time. A task that returns @c true and does not end on stop() is armed again at the
     * due time of the expiry that just fired plus the interval, so a late loop does not move the cadence to the time
     * the task returned. Calling this method before the executor is running is valid.
     *
     * An interval of zero is due on the next turn of the executor. An out-of-task start() arms now(), and a repeating
     * zero interval is due again as soon as that arm has run. An interval that would overflow the executor clock
     * saturates the same way a delayed post does, including the due time of the next repeat. Calling this from any
     * thread but the one that created the timer aborts.
     */
    void start() noexcept;

    /**
     * @brief Disarm the timer.
     *
     * From outside the task, this method drops the pending arm, so the task does not run, and makes isRunning()
     * @c false. The executor then has nothing queued for this timer. Stopping a timer that is already stopped does
     * nothing. A delayed post scheduled separately still runs.
     *
     * From inside the task, this method makes isRunning() @c false before it returns. When it is the last in-task
     * start() or stop(), the next arm is not scheduled, even if the task returns @c true. A second stop() inside the
     * same task, once the timer is already stopped, does nothing. Calling this from any thread but the one that
     * created the timer aborts.
     */
    void stop() noexcept;

    /**
     * @brief Read the time until the pending arm.
     *
     * This method follows the executor clock, so a test-injected clock makes it deterministic. It is zero when the
     * timer is not running, and it is clamped at zero when the arm is already due. While the task is executing, the
     * next arm is not yet armed, so the result is zero until the task returns. Calling this from any thread but the
     * one that created the timer aborts.
     *
     * @return The time left until the pending arm, or zero when there is none.
     */
    [[nodiscard]] Interval remainingTime() const noexcept;

    /**
     * @brief Adopt @p state as a timer.
     *
     * Only Timer can create a Key, so callers outside the class cannot call this constructor. adopt() passes that key
     * to std::make_unique.
     *
     * @param key A key that only Timer can create.
     * @param state The timer state to adopt.
     */
    explicit Timer(Key key, std::unique_ptr<State> state);

private:
    friend std::unique_ptr<Timer> detail::createTimer(detail::TaskRunner& runner, std::chrono::milliseconds interval,
                                                      MoveOnlyFunction<bool()> task);

    /// One queued arm. Destroying it without a newer arm having been posted leaves the timer not running.
    struct ArmTask;

    [[nodiscard]] bool isCreatorThread() const noexcept;
    void fired();
    void arm(std::chrono::milliseconds base) noexcept;
    void dropArm() noexcept;
    /// Clears a pending arm that the queue destroyed. An older arm does not clear the one fired() posted after it.
    void armDiscarded(std::uint64_t armId) noexcept;

    /// make_unique needs a public constructor. Key is private, so callers outside the class still cannot construct a Timer.
    [[nodiscard]] static std::unique_ptr<Timer> adopt(std::unique_ptr<State> state);

    std::unique_ptr<State> m_state;
};

} // namespace as
