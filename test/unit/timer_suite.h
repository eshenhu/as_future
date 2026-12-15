// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/executor.h"
#include "as/log/log.h"
#include "as/runtime.h"
#include "as/slow_task_limits.h"
#include "as/thread.h"
#include "as/timer.h"
#include "recording_sink.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

/// The timer suite (`docs/spec.md`, area `TM`), for every executor that arms timers on the shared task queue.
/// Each executor instantiates it once, in its own test binary, with a type that names the executor and its factory:
///
///     struct EventLoopTypes
///     {
///         using ExecutorType = as::EventLoop;
///         using FactoryType = as::EventLoopFactory;
///     };
///     AS_INSTANTIATE_TIMER_SUITE(EventLoop, EventLoopTypes);
///
/// Both types take `(SlowTaskLimits, detail::TaskRunner::Clock)` constructor arguments. Tests move the injected clock
/// and call poll(). They do not sleep, and they do not call run() to wait out an interval.
namespace as::testing_support {

/// Injectable clock: tests advance it; no sleep.
class TimerClock
{
public:
    void set(std::chrono::milliseconds now) noexcept
    {
        m_now = now;
    }

    void advance(std::chrono::milliseconds delta) noexcept
    {
        m_now += delta;
    }

    [[nodiscard]] std::chrono::milliseconds operator()() const noexcept
    {
        return m_now;
    }

private:
    std::chrono::milliseconds m_now{0};
};

[[nodiscard]] inline bool hasLibraryWarn(const std::vector<LoggedMessage>& messages)
{
    return std::ranges::any_of(
        messages, [](const LoggedMessage& message) { return message.contextId == "ASFT" && message.level == as::log::Level::Warn; });
}

[[nodiscard]] inline bool hasLibraryError(const std::vector<LoggedMessage>& messages)
{
    return std::ranges::any_of(
        messages, [](const LoggedMessage& message) { return message.contextId == "ASFT" && message.level == as::log::Level::Error; });
}

[[nodiscard]] inline int countLibraryMessages(const std::vector<LoggedMessage>& messages, as::log::Level level)
{
    return static_cast<int>(std::ranges::count_if(
        messages, [level](const LoggedMessage& message) { return message.contextId == "ASFT" && message.level == level; }));
}

template<typename Types>
class TimerSuiteTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_previousLevel = as::log::libraryContext().level();
        as::log::libraryContext().setLevel(as::log::Level::Warn);
        m_sink = std::make_shared<RecordingSink>();
        as::log::setSink(m_sink);
    }

    void TearDown() override
    {
        as::Runtime::terminate();
        as::log::setSink(nullptr);
        as::log::libraryContext().setLevel(m_previousLevel);
    }

    [[nodiscard]] std::unique_ptr<Executor> makeExecutor()
    {
        return makeExecutor(quietLimits());
    }

    [[nodiscard]] std::unique_ptr<Executor> makeExecutor(SlowTaskLimits limits)
    {
        return std::make_unique<typename Types::ExecutorType>(limits, clockFunction());
    }

    void bindCallingThread()
    {
        as::Runtime::initialize(std::make_unique<typename Types::FactoryType>(quietLimits(), clockFunction()));
    }

    [[nodiscard]] std::vector<LoggedMessage> messages() const
    {
        return m_sink->messages();
    }

    TimerClock& clock() noexcept
    {
        return m_clock;
    }

private:
    [[nodiscard]] static SlowTaskLimits quietLimits()
    {
        return {.maxWaitInQueueTime = std::chrono::milliseconds::zero(), .maxTaskExecutionTime = std::chrono::milliseconds::zero()};
    }

    [[nodiscard]] std::function<std::chrono::milliseconds()> clockFunction()
    {
        return [this] { return m_clock(); };
    }

    TimerClock m_clock;
    as::log::Level m_previousLevel = as::log::Level::Info;
    std::shared_ptr<RecordingSink> m_sink;
};

/// Death tests for timer contract violations. The stderr sink is installed so the abort message is visible with any
/// `//log:backend`, including `//log:null`.
template<typename Types>
class TimerSuiteDeathTest : public TimerSuiteTest<Types>
{
protected:
    void SetUp() override
    {
        TimerSuiteTest<Types>::SetUp();
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        installStderrTestSink();
    }
};

/// Runs @p call on another thread and keeps this thread alive until that call returns.
///
/// A death test that returned before @p call ran could exit with status 0. Join is the wrong way to wait: the abort
/// kills the process, so this thread would sit inside `pthread_join`, which deadlocks under TSan. The worker is
/// detached, and the future is set only when @p call returns.
template<typename Call>
void callFromAnotherThread(Call&& call)
{
    std::promise<void> returned;
    std::thread worker([&] {
        std::forward<Call>(call)();
        returned.set_value();
    });
    worker.detach();
    returned.get_future().wait();
}

TYPED_TEST_SUITE_P(TimerSuiteTest);
TYPED_TEST_SUITE_P(TimerSuiteDeathTest);

using namespace std::chrono_literals;

// TYPED_TEST_P declares a class named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-TM-004
TYPED_TEST_P(TimerSuiteTest, Given_TimerOnAHeldExecutor_When_TimePassesWithoutStart_Then_ItStaysIdleAndQueuesNothing)
{
    auto executor = this->makeExecutor();
    this->clock().set(1s);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return false;
    });

    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 100ms);
    EXPECT_FALSE(hasLibraryWarn(this->messages()));

    this->clock().advance(100ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-001, AS-TM-002, AS-TM-003, AS-TM-004
TYPED_TEST_P(TimerSuiteTest, Given_ConstructAndMakeTimer_When_NeitherIsStarted_Then_BothAreTheSameIdleTimer)
{
    static_assert(std::is_same_v<Timer::Task, MoveOnlyFunction<bool()>>);
    static_assert(std::is_same_v<Timer::Interval, std::chrono::milliseconds>);
    static_assert(!std::is_copy_constructible_v<Timer>);
    static_assert(!std::is_move_constructible_v<Timer>);
    static_assert(!std::is_copy_assignable_v<Timer>);
    static_assert(!std::is_move_assignable_v<Timer>);
    static_assert(std::is_same_v<decltype(std::declval<Executor&>().makeTimer(Timer::Interval{}, Timer::Task{})), std::unique_ptr<Timer>>);
    static_assert(std::is_same_v<decltype(Timer::construct(Timer::Interval{}, Timer::Task{})), std::unique_ptr<Timer>>);

    this->bindCallingThread();
    Executor& callingThread = *Executor::thisThread();
    const auto held = this->makeExecutor();
    this->clock().set(1s);
    int madeRuns = 0;
    int constructedRuns = 0;
    const auto made = callingThread.makeTimer(250ms, [&madeRuns] {
        ++madeRuns;
        return false;
    });
    const auto constructed = Timer::construct(250ms, [&constructedRuns] {
        ++constructedRuns;
        return false;
    });

    EXPECT_FALSE(made->isRunning());
    EXPECT_FALSE(constructed->isRunning());
    EXPECT_EQ(made->interval(), 250ms);
    EXPECT_EQ(constructed->interval(), 250ms);

    this->clock().advance(250ms);
    EXPECT_FALSE(callingThread.poll());
    EXPECT_FALSE(held->poll());
    EXPECT_EQ(madeRuns, 0);
    EXPECT_EQ(constructedRuns, 0);
}

// AS-TM-003, AS-TM-005, AS-TM-006, AS-TM-024
TYPED_TEST_P(TimerSuiteTest, Given_IdleTimer_When_StartedBeforeTheExecutorRuns_Then_AFalseTaskRunsOnceOnItsThread)
{
    auto executor = this->makeExecutor();
    this->clock().set(5s);
    int runs = 0;
    bool onExecutorThread = false;
    auto owned = std::make_unique<int>(7);
    const auto timer =
        executor->makeTimer(100ms, [executor = executor.get(), &runs, &onExecutorThread, owned = std::move(owned)]() mutable {
            ++runs;
            onExecutorThread = executor->isThisThread();
            if (*owned != 7) {
                runs += 100;
            }
            return false;
        });

    timer->start();

    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(runs, 0);
    EXPECT_FALSE(executor->poll());

    this->clock().advance(99ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    this->clock().advance(1ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(onExecutorThread);
    EXPECT_FALSE(timer->isRunning());

    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
}

// AS-TM-009
TYPED_TEST_P(TimerSuiteTest, Given_NegativeInterval_When_TheTimerIsConstructed_Then_ItBecomesZeroAndIsLoggedAtWarn)
{
    auto executor = this->makeExecutor();
    this->clock().set(3s);
    int runs = 0;
    const auto timer = executor->makeTimer(-1h, [&runs] {
        ++runs;
        return false;
    });

    EXPECT_EQ(timer->interval(), 0ms);
    EXPECT_TRUE(hasLibraryWarn(this->messages()));
    EXPECT_FALSE(timer->isRunning());

    timer->start();
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-010
TYPED_TEST_P(TimerSuiteTest, Given_ZeroInterval_When_Started_Then_ItIsDueOnTheNextPollAndDoesNotRunInline)
{
    auto executor = this->makeExecutor();
    this->clock().set(8s);
    int runs = 0;
    const auto timer = executor->makeTimer(0ms, [&runs] {
        ++runs;
        return false;
    });

    EXPECT_EQ(timer->interval(), 0ms);
    EXPECT_FALSE(hasLibraryWarn(this->messages()));

    timer->start();

    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-011
TYPED_TEST_P(TimerSuiteTest, Given_IntervalThatOverflowsTheClock_When_Started_Then_ItIsNotDueUntilTheSaturatedTime)
{
    auto executor = this->makeExecutor();
    this->clock().set(1ms);
    int runs = 0;
    const auto timer = executor->makeTimer(Timer::Interval::max(), [&runs] {
        ++runs;
        return false;
    });
    timer->start();

    EXPECT_TRUE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    this->clock().set(Timer::Interval::max() - 1ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(timer->isRunning());

    this->clock().set(Timer::Interval::max());
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-016
TYPED_TEST_P(TimerSuiteTest, Given_ArmedTimer_When_DestroyedBeforeItFires_Then_TheTaskNeverRunsAndItsCapturesAreReleased)
{
    struct Probe
    {
        bool* released = nullptr;

        Probe() = default;
        Probe(const Probe&) = delete;
        Probe& operator=(const Probe&) = delete;
        Probe(Probe&& other) noexcept
            : released{std::exchange(other.released, nullptr)}
        {}
        Probe& operator=(Probe&&) = delete;
        ~Probe()
        {
            if (released != nullptr) {
                *released = true;
            }
        }
    };

    auto executor = this->makeExecutor();
    this->clock().set(2s);
    int runs = 0;
    bool released = false;
    {
        Probe probe;
        probe.released = &released;
        auto timer = executor->makeTimer(100ms, [&runs, probe = std::move(probe)]() mutable {
            ++runs;
            return false;
        });
        timer->start();
        EXPECT_FALSE(released);
        timer.reset();
    }

    EXPECT_TRUE(released);
    EXPECT_EQ(runs, 0);
    this->clock().advance(100ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);
}

// AS-TM-014
TYPED_TEST_P(TimerSuiteTest, Given_DelayedPostAndAnArmedTimer_When_TheTimerIsDestroyed_Then_ThePostStillRuns)
{
    auto executor = this->makeExecutor();
    this->clock().set(4s);
    bool posted = false;
    int timerRuns = 0;
    executor->post(150ms, [&posted] { posted = true; });
    auto timer = executor->makeTimer(150ms, [&timerRuns] {
        ++timerRuns;
        return false;
    });
    timer->start();
    timer.reset();

    this->clock().advance(149ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_FALSE(posted);

    this->clock().advance(1ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_TRUE(posted);
    EXPECT_EQ(timerRuns, 0);
    EXPECT_FALSE(executor->poll());
}

// AS-TM-006
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTimer_When_TheLoopRunsAnArmLate_Then_TheNextDueStaysFiredDuePlusInterval)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return true;
    });
    timer->start();

    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(runs, 0);

    this->clock().set(1'099ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    // The arm was due at 1'100ms. The loop runs it 50ms late.
    this->clock().set(1'150ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(timer->isRunning());

    // Next due is 1'100ms + 100ms, not 1'150ms + 100ms.
    this->clock().set(1'199ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(1'200ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_TRUE(timer->isRunning());

    // The due time remembered for that arm is 1'200ms, so the one after it is 1'300ms.
    this->clock().set(1'299ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 2);

    this->clock().set(1'300ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 3);
    EXPECT_TRUE(timer->isRunning());
}

// AS-TM-012, AS-TM-014
TYPED_TEST_P(TimerSuiteTest, Given_RunningTimer_When_Stopped_Then_ALaterPollDoesNotRunTheTask)
{
    auto executor = this->makeExecutor();
    this->clock().set(2s);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return true;
    });
    timer->start();
    EXPECT_TRUE(timer->isRunning());

    timer->stop();

    EXPECT_FALSE(timer->isRunning());
    this->clock().advance(100ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);
    EXPECT_FALSE(timer->isRunning());

    timer->start();
    this->clock().advance(100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(timer->isRunning());

    timer->stop();
    EXPECT_FALSE(timer->isRunning());
    this->clock().advance(100ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
}

// AS-TM-012
TYPED_TEST_P(TimerSuiteTest, Given_StoppedTimer_When_StoppedAgain_Then_NothingChanges)
{
    auto executor = this->makeExecutor();
    this->clock().set(3s);
    int runs = 0;
    const auto timer = executor->makeTimer(80ms, [&runs] {
        ++runs;
        return false;
    });

    timer->stop();
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 80ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    timer->start();
    this->clock().advance(80ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());

    timer->stop();
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 80ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    timer->start();
    timer->stop();
    timer->stop();
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 80ms);
    this->clock().advance(80ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
}

// AS-TM-014
TYPED_TEST_P(TimerSuiteTest, Given_DelayedPostAndARunningTimer_When_TheTimerIsStopped_Then_ThePostStillRuns)
{
    auto executor = this->makeExecutor();
    this->clock().set(4s);
    bool posted = false;
    int timerRuns = 0;
    executor->post(150ms, [&posted] { posted = true; });
    const auto timer = executor->makeTimer(150ms, [&timerRuns] {
        ++timerRuns;
        return true;
    });
    timer->start();
    timer->stop();

    this->clock().advance(149ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_FALSE(posted);
    EXPECT_EQ(timerRuns, 0);

    this->clock().advance(1ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_TRUE(posted);
    EXPECT_EQ(timerRuns, 0);
    EXPECT_FALSE(executor->poll());
}

// AS-TM-013, AS-TM-014
TYPED_TEST_P(TimerSuiteTest, Given_RunningTimer_When_StartedAgain_Then_OnlyTheNewDueFires)
{
    auto executor = this->makeExecutor();
    this->clock().set(5'000ms);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return false;
    });
    timer->start();
    EXPECT_TRUE(timer->isRunning());

    this->clock().set(5'050ms);
    timer->start();
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(runs, 0);
    EXPECT_EQ(timer->remainingTime(), 100ms);

    this->clock().set(5'100ms);
    EXPECT_EQ(timer->remainingTime(), 50ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    this->clock().set(5'149ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    this->clock().set(5'150ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
}

// AS-TM-013, AS-TM-011
TYPED_TEST_P(TimerSuiteTest, Given_RunningTimer_When_RestartedPastTheClockLimit_Then_OnlyTheSaturatedDueFires)
{
    auto executor = this->makeExecutor();
    this->clock().set(1ms);
    int runs = 0;
    const auto timer = executor->makeTimer(Timer::Interval::max(), [&runs] {
        ++runs;
        return false;
    });
    timer->start();

    this->clock().set(10ms);
    timer->start();
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(runs, 0);

    this->clock().set(Timer::Interval::max() - 1ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(timer->isRunning());

    this->clock().set(Timer::Interval::max());
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
}

// AS-TM-006, AS-TM-011
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTimer_When_TheNextDueWouldOverflow_Then_ItSaturatesAtTheClockLimit)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    const auto interval = Timer::Interval::max() - 1'500ms;
    const auto timer = executor->makeTimer(interval, [&runs] {
        ++runs;
        return true;
    });
    timer->start();

    // First due is 1'000ms + (max - 1'500ms) = max - 500ms, which still fits.
    this->clock().set(Timer::Interval::max() - 501ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    this->clock().set(Timer::Interval::max() - 500ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(timer->isRunning());

    // firedDue + interval does not fit, so the next arm is due at max, not earlier.
    this->clock().set(Timer::Interval::max() - 1ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(Timer::Interval::max());
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_TRUE(timer->isRunning());
}

// AS-TM-015
TYPED_TEST_P(TimerSuiteTest, Given_Timer_When_RemainingTimeIsRead_Then_ItFollowsTheExecutorClockAndClampsAtZero)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return false;
    });

    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_FALSE(timer->isRunning());

    timer->start();
    EXPECT_EQ(timer->remainingTime(), 100ms);

    this->clock().advance(40ms);
    EXPECT_EQ(timer->remainingTime(), 60ms);

    timer->stop();
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    timer->start();
    EXPECT_EQ(timer->remainingTime(), 100ms);

    this->clock().advance(100ms);
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_TRUE(timer->isRunning());

    this->clock().advance(20ms);
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
}

// AS-TM-015, AS-TM-006
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTimer_When_ItsTaskRuns_Then_RemainingTimeIsZeroUntilTheNextDue)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    Timer::Interval duringTask = 999ms;
    const Timer* self = nullptr;
    const auto timer = executor->makeTimer(100ms, [&] {
        ++runs;
        duringTask = self->remainingTime();
        this->clock().advance(30ms);
        return true;
    });
    self = timer.get();
    timer->start();

    // Due at 1'100ms. The loop runs the task at 1'150ms, and the task itself moves the clock to 1'180ms.
    this->clock().set(1'150ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(duringTask, 0ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 20ms);

    this->clock().set(1'199ms);
    EXPECT_EQ(timer->remainingTime(), 1ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(1'200ms);
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
}

// AS-TM-010
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingZeroInterval_When_Polled_Then_EachPollRunsOneTask)
{
    auto executor = this->makeExecutor();
    this->clock().set(8s);
    int runs = 0;
    const auto timer = executor->makeTimer(0ms, [&runs] {
        ++runs;
        return runs < 3;
    });
    timer->start();

    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_TRUE(timer->isRunning());

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 3);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 3);
}

// AS-TM-007, AS-TM-008
TYPED_TEST_P(TimerSuiteTest, Given_StoppedTimer_When_SetInterval_Then_TheNextStartArmsThatInterval)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    const auto timer = executor->makeTimer(500ms, [&runs] {
        ++runs;
        return false;
    });

    timer->setInterval(200ms);

    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 200ms);
    EXPECT_FALSE(hasLibraryError(this->messages()));
    EXPECT_FALSE(hasLibraryWarn(this->messages()));
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    timer->start();
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 200ms);
    EXPECT_EQ(runs, 0);

    this->clock().set(1'199ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);
    EXPECT_EQ(timer->remainingTime(), 1ms);

    this->clock().set(1'200ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());

    // Stopped after the run. The next start arms the interval set now, not the one just used.
    timer->setInterval(40ms);
    EXPECT_EQ(timer->interval(), 40ms);
    EXPECT_FALSE(hasLibraryError(this->messages()));
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    timer->start();
    EXPECT_EQ(timer->remainingTime(), 40ms);
    this->clock().set(1'239ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(1'240ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 40ms);
}

// AS-TM-009, AS-TM-007, AS-TM-008
TYPED_TEST_P(TimerSuiteTest, Given_StoppedTimer_When_SetIntervalIsNegative_Then_ItBecomesZeroAndIsLoggedAtWarn)
{
    auto executor = this->makeExecutor();
    this->clock().set(2s);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return false;
    });
    timer->start();
    timer->stop();

    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 100ms);
    EXPECT_FALSE(hasLibraryWarn(this->messages()));
    EXPECT_FALSE(hasLibraryError(this->messages()));

    timer->setInterval(-1h);

    EXPECT_EQ(timer->interval(), 0ms);
    EXPECT_TRUE(hasLibraryWarn(this->messages()));
    EXPECT_FALSE(hasLibraryError(this->messages()));
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    timer->start();
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 0ms);
}

// AS-TM-007, AS-TM-008
TYPED_TEST_P(TimerSuiteTest, Given_StoppedTimer_When_SetTask_Then_TheNextRunInvokesTheNewTaskAndReleasesThePreviousCaptures)
{
    auto executor = this->makeExecutor();
    this->clock().set(4s);
    int oldRuns = 0;
    int newRuns = 0;
    auto kept = std::make_shared<int>(1);
    const std::weak_ptr<int> previous = kept;
    const auto timer = executor->makeTimer(80ms, [&oldRuns, kept = std::move(kept)] {
        ++oldRuns;
        return false;
    });
    timer->start();
    timer->stop();

    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(previous.expired());
    EXPECT_EQ(timer->interval(), 80ms);

    timer->setTask([&newRuns] {
        ++newRuns;
        return false;
    });

    EXPECT_TRUE(previous.expired());
    EXPECT_FALSE(hasLibraryError(this->messages()));
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 80ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(oldRuns, 0);
    EXPECT_EQ(newRuns, 0);

    timer->start();
    EXPECT_EQ(timer->remainingTime(), 80ms);
    this->clock().advance(79ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(oldRuns, 0);
    EXPECT_EQ(newRuns, 0);

    this->clock().advance(1ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(oldRuns, 0);
    EXPECT_EQ(newRuns, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-008
TYPED_TEST_P(TimerSuiteTest, Given_RunningTimer_When_SetIntervalOrSetTask_Then_CheckReportsErrorAndTheTimerStaysUnchanged)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int armedRuns = 0;
    int replacementRuns = 0;
    auto armedKept = std::make_shared<int>(1);
    const std::weak_ptr<int> armedCapture = armedKept;
    auto rejectedKept = std::make_shared<int>(2);
    const std::weak_ptr<int> rejectedCapture = rejectedKept;
    const auto timer = executor->makeTimer(100ms, [&armedRuns, armedKept = std::move(armedKept)] {
        ++armedRuns;
        return false;
    });
    timer->start();

    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 100ms);
    EXPECT_EQ(timer->remainingTime(), 100ms);
    EXPECT_FALSE(armedCapture.expired());
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Error), 0);
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Warn), 0);

    timer->setInterval(250ms);

    EXPECT_EQ(timer->interval(), 100ms);
    EXPECT_EQ(timer->remainingTime(), 100ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Error), 1);
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Warn), 0);

    // A negative value is the same Error. It is not truncated and not stored.
    timer->setInterval(-1h);

    EXPECT_EQ(timer->interval(), 100ms);
    EXPECT_EQ(timer->remainingTime(), 100ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Error), 2);
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Warn), 0);

    timer->setTask([&replacementRuns, rejectedKept = std::move(rejectedKept)] {
        ++replacementRuns;
        return false;
    });

    EXPECT_TRUE(rejectedCapture.expired());
    EXPECT_FALSE(armedCapture.expired());
    EXPECT_EQ(timer->interval(), 100ms);
    EXPECT_EQ(timer->remainingTime(), 100ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Error), 3);
    EXPECT_EQ(countLibraryMessages(this->messages(), as::log::Level::Warn), 0);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(armedRuns, 0);
    EXPECT_EQ(replacementRuns, 0);

    this->clock().set(1'099ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(armedRuns, 0);
    EXPECT_EQ(replacementRuns, 0);

    this->clock().set(1'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(armedRuns, 1);
    EXPECT_EQ(replacementRuns, 0);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 100ms);
}

// AS-TM-018, AS-TM-006
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTimer_When_TheTaskCallsStop_Then_ItDoesNotRunAgain)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    bool runningAtEntry = false;
    bool runningAfterStop = true;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(100ms, [&] {
        ++runs;
        runningAtEntry = self->isRunning();
        self->stop();
        runningAfterStop = self->isRunning();
        return true;
    });
    self = timer.get();
    timer->start();

    this->clock().set(1'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(runningAtEntry);
    EXPECT_FALSE(runningAfterStop);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    this->clock().set(1'199ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(1'200ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
}

// AS-TM-007, AS-TM-018
TYPED_TEST_P(TimerSuiteTest, Given_TaskThatCallsStop_When_SetTask_Then_OldCapturesLiveUntilReturnAndTheNextPollRunsTheNewTask)
{
    auto executor = this->makeExecutor();
    this->clock().set(3'000ms);
    int oldRuns = 0;
    int newRuns = 0;
    // 1 on entry, 2 just before setTask, 3 after setTask returns and the old call is still using its captures.
    int phase = 0;
    int releasePhase = 0;
    struct Capture
    {
        int* phase = nullptr;
        int* releasePhase = nullptr;

        ~Capture()
        {
            *releasePhase = *phase;
        }

        Capture() = default;
        Capture(const Capture&) = delete;
        Capture& operator=(const Capture&) = delete;
        Capture(Capture&&) = delete;
        Capture& operator=(Capture&&) = delete;
    };
    auto kept = std::make_shared<Capture>();
    kept->phase = &phase;
    kept->releasePhase = &releasePhase;
    const std::weak_ptr<Capture> previous = kept;
    bool runningAfterStop = true;
    bool aliveAfterSetTask = false;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(50ms, [&, kept = std::move(kept)] {
        ++oldRuns;
        phase = 1;
        self->stop();
        runningAfterStop = self->isRunning();
        phase = 2;
        self->setTask([&newRuns] {
            ++newRuns;
            return false;
        });
        aliveAfterSetTask = !previous.expired();
        phase = 3;
        return true;
    });
    self = timer.get();
    timer->start();

    this->clock().set(3'050ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(oldRuns, 1);
    EXPECT_EQ(newRuns, 0);
    EXPECT_FALSE(runningAfterStop);
    EXPECT_TRUE(aliveAfterSetTask);
    EXPECT_EQ(releasePhase, 3);
    EXPECT_TRUE(previous.expired());
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(hasLibraryError(this->messages()));
    EXPECT_EQ(timer->interval(), 50ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(oldRuns, 1);
    EXPECT_EQ(newRuns, 0);

    timer->start();
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 50ms);
    EXPECT_EQ(oldRuns, 1);
    EXPECT_EQ(newRuns, 0);

    this->clock().advance(49ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(oldRuns, 1);
    EXPECT_EQ(newRuns, 0);

    this->clock().advance(1ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(oldRuns, 1);
    EXPECT_EQ(newRuns, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 50ms);
}

// AS-TM-012, AS-TM-018
TYPED_TEST_P(TimerSuiteTest, Given_TaskThatStops_When_StopIsCalledAgain_Then_TheSecondStopChangesNothing)
{
    auto executor = this->makeExecutor();
    this->clock().set(2'000ms);
    int runs = 0;
    bool runningAfterFirst = true;
    bool runningAfterSecond = true;
    Timer::Interval remainingAfterFirst = 1ms;
    Timer::Interval remainingAfterSecond = 1ms;
    Timer::Interval intervalAfterFirst = 0ms;
    Timer::Interval intervalAfterSecond = 0ms;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(80ms, [&] {
        ++runs;
        self->stop();
        runningAfterFirst = self->isRunning();
        remainingAfterFirst = self->remainingTime();
        intervalAfterFirst = self->interval();
        self->stop();
        runningAfterSecond = self->isRunning();
        remainingAfterSecond = self->remainingTime();
        intervalAfterSecond = self->interval();
        return true;
    });
    self = timer.get();
    timer->start();

    this->clock().set(2'080ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(runningAfterFirst);
    EXPECT_FALSE(runningAfterSecond);
    EXPECT_EQ(remainingAfterFirst, 0ms);
    EXPECT_EQ(remainingAfterSecond, remainingAfterFirst);
    EXPECT_EQ(intervalAfterFirst, 80ms);
    EXPECT_EQ(intervalAfterSecond, intervalAfterFirst);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    this->clock().set(2'160ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    timer->start();
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->interval(), 80ms);
    EXPECT_EQ(timer->remainingTime(), 80ms);

    this->clock().set(2'239ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(2'240ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-019, AS-TM-006, AS-TM-015
TYPED_TEST_P(TimerSuiteTest, Given_OneShotTask_When_ItCallsStart_Then_TheNextRunWaitsUntilFiredDuePlusInterval)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    int runsAfterStart = 0;
    bool runningAtEntry = false;
    bool runningAfterStart = false;
    Timer::Interval remainingDuringTask = 1ms;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(100ms, [&] {
        ++runs;
        if (runs > 1) {
            return false;
        }
        runningAtEntry = self->isRunning();
        self->start();
        runningAfterStart = self->isRunning();
        remainingDuringTask = self->remainingTime();
        runsAfterStart = runs;
        return false;
    });
    self = timer.get();
    timer->start();

    // Due at 1'100ms. The loop runs the task 50ms late, so the clock is not that due time.
    this->clock().set(1'150ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(runsAfterStart, 1);
    EXPECT_TRUE(runningAtEntry);
    EXPECT_TRUE(runningAfterStart);
    EXPECT_EQ(remainingDuringTask, 0ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 50ms);

    this->clock().set(1'199ms);
    EXPECT_EQ(timer->remainingTime(), 1ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(1'200ms);
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());

    this->clock().set(1'300ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 2);
}

// AS-TM-019, AS-TM-006
TYPED_TEST_P(TimerSuiteTest, Given_TaskThatStartsItself_When_TheNextDueIsAlreadyPast_Then_TheNextPollRunsItOnce)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    int runsAfterStart = 0;
    bool runningAfterStart = false;
    Timer::Interval remainingDuringTask = 1ms;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(100ms, [&] {
        ++runs;
        if (runs > 1) {
            return false;
        }
        self->start();
        runningAfterStart = self->isRunning();
        remainingDuringTask = self->remainingTime();
        runsAfterStart = runs;
        return false;
    });
    self = timer.get();
    timer->start();

    // Due at 1'100ms. At 1'500ms the following due, 1'200ms, is already past, and now() + interval is 1'600ms.
    this->clock().set(1'500ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(runsAfterStart, 1);
    EXPECT_TRUE(runningAfterStart);
    EXPECT_EQ(remainingDuringTask, 0ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 2);
}

// AS-TM-020, AS-TM-006, AS-TM-018
TYPED_TEST_P(TimerSuiteTest, Given_TaskThatStartsAndStops_When_TheLastCallIsStop_Then_ItDoesNotRunAgain)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    bool runningAfterStart = false;
    bool runningAfterLastStop = true;
    Timer::Interval remainingAfterStart = 1ms;
    Timer::Interval remainingAfterLastStop = 1ms;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(100ms, [&] {
        ++runs;
        self->start();
        runningAfterStart = self->isRunning();
        remainingAfterStart = self->remainingTime();
        self->stop();
        self->start();
        self->stop();
        runningAfterLastStop = self->isRunning();
        remainingAfterLastStop = self->remainingTime();
        return true;
    });
    self = timer.get();
    timer->start();

    this->clock().set(1'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(runningAfterStart);
    EXPECT_EQ(remainingAfterStart, 0ms);
    EXPECT_FALSE(runningAfterLastStop);
    EXPECT_EQ(remainingAfterLastStop, 0ms);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    this->clock().set(1'200ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(1'300ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-020, AS-TM-014, AS-TM-019, AS-TM-006
TYPED_TEST_P(TimerSuiteTest, Given_TaskThatTogglesStartAndStop_When_TheLastCallIsStart_Then_OneLaterRunIsPending)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    bool runningAfterMiddleStop = true;
    bool runningAfterLastStart = false;
    Timer::Interval remainingDuringTask = 1ms;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(100ms, [&] {
        ++runs;
        if (runs > 1) {
            return false;
        }
        self->stop();
        self->start();
        self->stop();
        runningAfterMiddleStop = self->isRunning();
        self->start();
        self->stop();
        self->start();
        runningAfterLastStart = self->isRunning();
        remainingDuringTask = self->remainingTime();
        return false;
    });
    self = timer.get();
    timer->start();

    this->clock().set(1'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(runningAfterMiddleStop);
    EXPECT_TRUE(runningAfterLastStart);
    EXPECT_EQ(remainingDuringTask, 0ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 100ms);

    this->clock().set(1'199ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(timer->remainingTime(), 1ms);

    this->clock().set(1'200ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_EQ(timer->remainingTime(), 0ms);
}

// AS-TM-020, AS-TM-014, AS-TM-006
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTask_When_ItEndsOnStart_Then_TheNextDueFiresOnce)
{
    auto executor = this->makeExecutor();
    this->clock().set(3'000ms);
    int runs = 0;
    Timer::Interval remainingDuringTask = 1ms;
    Timer* self = nullptr;
    const auto timer = executor->makeTimer(50ms, [&] {
        ++runs;
        if (runs > 1) {
            return false;
        }
        self->stop();
        self->start();
        self->stop();
        self->start();
        remainingDuringTask = self->remainingTime();
        return true;
    });
    self = timer.get();
    timer->start();

    this->clock().set(3'050ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(remainingDuringTask, 0ms);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 50ms);

    this->clock().set(3'099ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);

    this->clock().set(3'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 2);
}

// AS-TM-021
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTimer_When_TheClockJumpsPastSeveralIntervals_Then_EachPollRunsOneMissedRunInOrder)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    int runs = 0;
    const auto timer = executor->makeTimer(100ms, [&runs] {
        ++runs;
        return true;
    });
    timer->start();

    // First due is 1'100ms. The clock jumps past 1'200ms, 1'300ms and 1'400ms.
    this->clock().set(1'450ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(timer->isRunning());
    // The next run is due at 1'200ms, already past, and this poll does not run it.
    EXPECT_EQ(timer->remainingTime(), 0ms);

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_EQ(timer->remainingTime(), 0ms);

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 3);
    EXPECT_EQ(timer->remainingTime(), 0ms);

    // The next run is due at 1'400ms, so the one after it is due at 1'500ms.
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 4);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 50ms);

    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 4);

    this->clock().set(1'499ms);
    EXPECT_EQ(timer->remainingTime(), 1ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 4);

    this->clock().set(1'500ms);
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 5);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 100ms);
}

// AS-TM-022, AS-TM-010
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingZeroInterval_When_RunUntilTheTaskReturnsFalse_Then_ItDoesNotRunAgain)
{
    const auto executor = this->makeExecutor();
    this->clock().set(8s);
    int runs = 0;
    Executor* loop = executor.get();
    const auto timer = loop->makeTimer(0ms, [&] {
        ++runs;
        if (runs == 3) {
            loop->stop();
            return false;
        }
        return true;
    });
    timer->start();

    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(loop->run(), 0);
    EXPECT_EQ(runs, 3);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_FALSE(loop->poll());
    EXPECT_EQ(runs, 3);
}

// AS-TM-022, AS-TM-018
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingZeroInterval_When_RunUntilTheTaskCallsStop_Then_ItDoesNotRunAgain)
{
    const auto executor = this->makeExecutor();
    this->clock().set(8s);
    int runs = 0;
    bool runningAfterStop = true;
    Executor* loop = executor.get();
    Timer* self = nullptr;
    const auto timer = loop->makeTimer(0ms, [&] {
        ++runs;
        if (runs == 3) {
            self->stop();
            runningAfterStop = self->isRunning();
            loop->stop();
            return true;
        }
        return true;
    });
    self = timer.get();
    timer->start();

    EXPECT_EQ(loop->run(), 0);
    EXPECT_EQ(runs, 3);
    EXPECT_FALSE(runningAfterStop);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
    EXPECT_FALSE(loop->poll());
    EXPECT_EQ(runs, 3);
}

// AS-TM-022, AS-EX-008
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingZeroInterval_When_TheExecutorStops_Then_TheTimerStaysRunningAndALaterPollRunsIt)
{
    const auto executor = this->makeExecutor();
    this->clock().set(8s);
    int runs = 0;
    Executor* loop = executor.get();
    const auto timer = loop->makeTimer(0ms, [&] {
        ++runs;
        if (runs == 3) {
            loop->stop(4);
        }
        return true;
    });
    timer->start();

    EXPECT_EQ(loop->run(), 4);
    EXPECT_EQ(runs, 3);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);

    EXPECT_TRUE(loop->poll());
    EXPECT_EQ(runs, 4);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_EQ(timer->remainingTime(), 0ms);
}

// AS-TM-023, AS-EX-004
TYPED_TEST_P(TimerSuiteTest, Given_DelayedPostThenATimer_When_BothAreDueTogether_Then_ThePostRunsFirst)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    std::vector<int> order;
    executor->post(100ms, [&order] { order.push_back(1); });
    const auto timer = executor->makeTimer(100ms, [&order] {
        order.push_back(2);
        return false;
    });
    timer->start();

    this->clock().set(1'099ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_TRUE(order.empty());
    EXPECT_TRUE(timer->isRunning());

    this->clock().set(1'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(order, (std::vector<int>{1, 2}));
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
}

// AS-TM-023, AS-EX-004
TYPED_TEST_P(TimerSuiteTest, Given_TimerThenADelayedPost_When_BothAreDueTogether_Then_TheTimerRunsFirst)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    std::vector<int> order;
    const auto timer = executor->makeTimer(100ms, [&order] {
        order.push_back(1);
        return false;
    });
    timer->start();
    executor->post(100ms, [&order] { order.push_back(2); });

    this->clock().set(1'099ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_TRUE(order.empty());
    EXPECT_TRUE(timer->isRunning());

    this->clock().set(1'100ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(order, (std::vector<int>{1, 2}));
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(executor->poll());
}

// AS-TM-023
TYPED_TEST_P(TimerSuiteTest, Given_TwoTimers_When_BothAreDueTogether_Then_TheyRunInTheOrderTheyWereStarted)
{
    auto executor = this->makeExecutor();
    this->clock().set(2'000ms);
    std::vector<int> order;
    const auto first = executor->makeTimer(50ms, [&order] {
        order.push_back(1);
        return false;
    });
    const auto second = executor->makeTimer(50ms, [&order] {
        order.push_back(2);
        return false;
    });
    first->start();
    second->start();

    this->clock().set(2'049ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_TRUE(order.empty());

    this->clock().set(2'050ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(order, (std::vector<int>{1, 2}));
    EXPECT_FALSE(first->isRunning());
    EXPECT_FALSE(second->isRunning());
    EXPECT_FALSE(executor->poll());
}

// AS-TM-021, AS-EX-009
TYPED_TEST_P(TimerSuiteTest, Given_ClockJump_When_ADelayedPostIsAlsoDue_Then_PollRunsThatPostAndOneTimerRun)
{
    auto executor = this->makeExecutor();
    this->clock().set(1'000ms);
    std::vector<int> order;
    const auto timer = executor->makeTimer(100ms, [&order] {
        order.push_back(1);
        return true;
    });
    timer->start();
    executor->post(400ms, [&order] { order.push_back(2); });

    // The timer is due at 1'100ms. The post is due at 1'400ms. The clock is past both.
    this->clock().set(1'450ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(order, (std::vector<int>{1, 2}));
    EXPECT_TRUE(timer->isRunning());

    // The timer run just scheduled, due at 1'200ms, waits for the next poll.
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(order, (std::vector<int>{1, 2, 1}));
    EXPECT_EQ(timer->remainingTime(), 0ms);
}

// AS-TM-030, AS-EX-019
TYPED_TEST_P(TimerSuiteTest, Given_RepeatingTimer_When_EachRunIsPolledAtItsDueTime_Then_QueueWaitIsNotWarned)
{
    auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    int runs = 0;
    const auto timer = executor->makeTimer(1s, [&runs] {
        ++runs;
        return runs < 2;
    });
    timer->start();

    // First due is 1s. Running it 50ms late stays inside the 100ms limit. The next due stays 2s.
    this->clock().set(1'050ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(timer->isRunning());
    EXPECT_FALSE(hasWarnContaining(this->messages(), "Event queue congested"));

    // 2s is 950ms after that run returned. The wait that counts is from 2s, so polling there does not warn.
    this->clock().set(2'000ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 2);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_FALSE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-TM-030, AS-EX-019
TYPED_TEST_P(TimerSuiteTest, Given_Timer_When_RunLaterThanTheQueueLimit_Then_QueueWaitIsWarned)
{
    auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    int runs = 0;
    const auto timer = executor->makeTimer(1s, [&runs] {
        ++runs;
        return false;
    });
    timer->start();

    // Due at 1s. 101ms after that due exceeds the 100ms limit; the interval itself is already longer than the limit.
    this->clock().set(1'101ms);
    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_TRUE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-TM-030
TYPED_TEST_P(TimerSuiteTest, Given_ArmedTimer_When_StoppedOrDestroyedBeforeItFires_Then_ItDoesNotWarn)
{
    auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 50ms});
    this->clock().set(0ms);
    int stoppedRuns = 0;
    int destroyedRuns = 0;
    const auto stopped = executor->makeTimer(1s, [&stoppedRuns] {
        ++stoppedRuns;
        return true;
    });
    stopped->start();
    {
        auto destroyed = executor->makeTimer(1s, [&destroyedRuns] {
            ++destroyedRuns;
            return true;
        });
        destroyed->start();
        this->clock().set(5s);
        destroyed.reset();
    }
    stopped->stop();

    EXPECT_EQ(stoppedRuns, 0);
    EXPECT_EQ(destroyedRuns, 0);
    EXPECT_FALSE(stopped->isRunning());
    EXPECT_FALSE(hasLibraryWarn(this->messages()));
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(stoppedRuns, 0);
    EXPECT_EQ(destroyedRuns, 0);
    EXPECT_FALSE(hasLibraryWarn(this->messages()));
}

// AS-TM-030, AS-EX-019
TYPED_TEST_P(TimerSuiteTest, Given_TimerTask_When_ItRunsLongerThanTheExecutionLimit_Then_ExecutionIsWarned)
{
    auto executor = this->makeExecutor({.maxWaitInQueueTime = 0ms, .maxTaskExecutionTime = 50ms});
    this->clock().set(4s);
    int runs = 0;
    const auto timer = executor->makeTimer(0ms, [this, &runs] {
        ++runs;
        this->clock().advance(51ms);
        return false;
    });
    timer->start();

    EXPECT_TRUE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    EXPECT_TRUE(hasWarnContaining(this->messages(), "Event handling stalled"));
    EXPECT_FALSE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-TM-001, AS-TM-005, AS-TM-024
TYPED_TEST_P(TimerSuiteTest, Given_TimerFromConstruct_When_Started_Then_ItRunsOnlyOnTheCallingThreadsExecutor)
{
    this->bindCallingThread();
    Executor& callingThread = *Executor::thisThread();
    const auto held = this->makeExecutor();
    this->clock().set(1s);
    int runs = 0;
    bool onCallingThread = false;
    const auto timer = Timer::construct(40ms, [&callingThread, &runs, &onCallingThread] {
        ++runs;
        onCallingThread = callingThread.isThisThread();
        return false;
    });
    timer->start();
    EXPECT_EQ(runs, 0);

    this->clock().advance(40ms);
    EXPECT_FALSE(held->poll());
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(callingThread.poll());
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(onCallingThread);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteTest, Given_CreatingThread_When_MethodsAreCalledBeforeTheExecutorRuns_Then_TheyDoNotAbort)
{
    auto executor = this->makeExecutor();
    int runs = 0;
    {
        const auto timer = executor->makeTimer(100ms, [&runs] {
            ++runs;
            return false;
        });
        EXPECT_EQ(timer->interval(), 100ms);
        EXPECT_FALSE(timer->isRunning());
        EXPECT_EQ(timer->remainingTime(), 0ms);
        timer->setInterval(40ms);
        EXPECT_EQ(timer->interval(), 40ms);
        timer->setTask([&runs] {
            ++runs;
            return false;
        });
        timer->stop();
        EXPECT_FALSE(timer->isRunning());
        timer->start();
        EXPECT_TRUE(timer->isRunning());
        EXPECT_EQ(timer->remainingTime(), 40ms);
        EXPECT_EQ(runs, 0);
    }
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 0);

    this->bindCallingThread();
    int constructedRuns = 0;
    {
        const auto constructed = Timer::construct(25ms, [&constructedRuns] {
            ++constructedRuns;
            return false;
        });
        EXPECT_EQ(constructed->interval(), 25ms);
        EXPECT_FALSE(constructed->isRunning());
        EXPECT_EQ(constructed->remainingTime(), 0ms);
        constructed->setInterval(10ms);
        constructed->setTask([&constructedRuns] {
            ++constructedRuns;
            return false;
        });
        constructed->stop();
        constructed->start();
        EXPECT_TRUE(constructed->isRunning());
        EXPECT_EQ(constructed->interval(), 10ms);
        EXPECT_EQ(constructed->remainingTime(), 10ms);
        EXPECT_EQ(constructedRuns, 0);
    }
    EXPECT_FALSE(Executor::thisThread()->poll());
    EXPECT_EQ(constructedRuns, 0);
}

// AS-TM-025, AS-EX-015, AS-EX-016
TYPED_TEST_P(TimerSuiteTest, Given_TimerTaskThatThrows_When_Polled_Then_TheHandlerRunsAndTheTimerStops)
{
    auto executor = this->makeExecutor();
    const auto executorThread = std::this_thread::get_id();
    std::string handled;
    std::thread::id handledOn;
    std::vector<LoggedMessage> loggedBeforeHandler;
    bool nextRan = false;
    int runs = 0;
    executor->setExceptionHandler([&](const std::exception_ptr& error) {
        handledOn = std::this_thread::get_id();
        loggedBeforeHandler = this->messages();
        try {
            std::rethrow_exception(error);
        } catch (const std::runtime_error& exception) {
            handled = exception.what();
        }
    });
    const auto timer = executor->makeTimer(0ms, [&runs] {
        ++runs;
        if (runs == 1) {
            throw std::runtime_error{"timer failed"};
        }
        return true;
    });
    timer->start();
    executor->post([&nextRan] { nextRan = true; });

    EXPECT_TRUE(executor->poll());

    EXPECT_EQ(runs, 1);
    EXPECT_EQ(handled, "timer failed");
    EXPECT_EQ(handledOn, executorThread);
    EXPECT_TRUE(nextRan);
    EXPECT_FALSE(timer->isRunning());
    ASSERT_FALSE(loggedBeforeHandler.empty());
    EXPECT_EQ(loggedBeforeHandler.front().contextId, "ASFT");
    EXPECT_EQ(loggedBeforeHandler.front().level, as::log::Level::Error);
    EXPECT_NE(loggedBeforeHandler.front().text.find("timer failed"), std::string::npos);

    this->clock().advance(1h);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-025
TYPED_TEST_P(TimerSuiteTest, Given_TimerTaskThatStartsThenThrows_When_Polled_Then_ItDoesNotRunAgain)
{
    auto executor = this->makeExecutor();
    int runs = 0;
    bool handled = false;
    std::unique_ptr<Timer> timer;
    executor->setExceptionHandler([&handled](const std::exception_ptr& /*error*/) { handled = true; });
    timer = executor->makeTimer(0ms, [&runs, &timer] {
        ++runs;
        timer->start();
        if (runs == 1) {
            throw std::runtime_error{"started then failed"};
        }
        return false;
    });
    timer->start();

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(handled);
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
    // A zero interval armed by that start() would be due on this poll. The throw leaves nothing armed.
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(timer->isRunning());
}

// AS-TM-026, AS-EX-017
TYPED_TEST_P(TimerSuiteTest, Given_HandlerThatThrows_When_ATimerArmIsPending_Then_TheDiscardLeavesItStopped)
{
    auto executor = this->makeExecutor();
    int pendingRuns = 0;
    int thrownRuns = 0;
    const auto pending = executor->makeTimer(1h, [&pendingRuns] {
        ++pendingRuns;
        return true;
    });
    const auto throwing = executor->makeTimer(0ms, [&thrownRuns] {
        ++thrownRuns;
        if (thrownRuns == 1) {
            throw std::runtime_error{"timer failed"};
        }
        return true;
    });
    executor->setExceptionHandler([](const std::exception_ptr& /*error*/) { throw std::logic_error{"handler gave up"}; });
    pending->start();
    throwing->start();

    EXPECT_THROW(std::ignore = executor->poll(), std::logic_error);

    EXPECT_EQ(thrownRuns, 1);
    EXPECT_EQ(pendingRuns, 0);
    EXPECT_FALSE(throwing->isRunning());
    EXPECT_FALSE(pending->isRunning());
    EXPECT_FALSE(executor->isThisThread());

    this->clock().advance(2h);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(thrownRuns, 1);
    EXPECT_EQ(pendingRuns, 0);
    EXPECT_FALSE(pending->isRunning());
    EXPECT_FALSE(throwing->isRunning());
}

/// Joins a Thread on destruction, including when a fatal assertion returns from the test.
struct JoinGuard
{
    Thread& thread;
    bool joined = false;

    explicit JoinGuard(Thread& owner) noexcept
        : thread{owner}
    {}

    JoinGuard(const JoinGuard&) = delete;
    JoinGuard& operator=(const JoinGuard&) = delete;
    JoinGuard(JoinGuard&&) = delete;
    JoinGuard& operator=(JoinGuard&&) = delete;

    void join() noexcept
    {
        if (!joined) {
            thread.syncJoin();
            joined = true;
        }
    }

    ~JoinGuard()
    {
        join();
    }
};

/// Counts as the timer task's lifetime. Move leaves the source empty so only the task's copy reports destruction.
struct TaskLifetime
{
    std::shared_ptr<std::atomic<bool>> destroyed;

    explicit TaskLifetime(std::shared_ptr<std::atomic<bool>> flag) noexcept
        : destroyed{std::move(flag)}
    {}

    TaskLifetime(const TaskLifetime&) = delete;
    TaskLifetime& operator=(const TaskLifetime&) = delete;

    TaskLifetime(TaskLifetime&& other) noexcept
        : destroyed{std::move(other.destroyed)}
    {}

    TaskLifetime& operator=(TaskLifetime&&) = delete;

    ~TaskLifetime()
    {
        if (destroyed) {
            destroyed->store(true);
        }
    }
};

/// What the worker records around a join. The test thread only reads the atomics.
struct WorkerTimerObservation
{
    std::atomic<bool> runningBeforeJoin{false};
    std::atomic<bool> runningAfterDiscard{true};
    std::atomic<bool> taskAliveAfterDiscard{false};
    std::atomic<int> runs{0};
    std::atomic<bool> recorded{false};
};

/// The timer created on a worker. Destroyed with that thread, which is the only thread allowed to touch it.
struct WorkerTimerSlot
{
    std::shared_ptr<WorkerTimerObservation> observation;
    std::shared_ptr<std::atomic<bool>> taskDestroyed;
    std::unique_ptr<Timer> timer;

    WorkerTimerSlot() = default;
    WorkerTimerSlot(const WorkerTimerSlot&) = delete;
    WorkerTimerSlot& operator=(const WorkerTimerSlot&) = delete;
    WorkerTimerSlot(WorkerTimerSlot&&) = delete;
    WorkerTimerSlot& operator=(WorkerTimerSlot&&) = delete;

    ~WorkerTimerSlot()
    {
        if (!observation || !timer) {
            return;
        }
        // discardQueuedTasks has already run on this thread. Read isRunning here, then destroy the timer here.
        const bool taskStillHeld = !taskDestroyed || !taskDestroyed->load();
        observation->taskAliveAfterDiscard.store(taskStillHeld);
        observation->runningAfterDiscard.store(timer->isRunning());
        timer.reset();
        observation->recorded.store(true);
    }
};

inline WorkerTimerSlot& workerTimerSlot()
{
    thread_local WorkerTimerSlot slot;
    return slot;
}

/// True when @p T exposes makeTimer. Thread must not: callers use its executor.
template<typename T>
inline constexpr bool hasMakeTimer = requires(T& object) { object.makeTimer(std::chrono::milliseconds{0}, [] { return false; }); };

// AS-TM-027
TYPED_TEST_P(TimerSuiteTest, Given_Thread_When_MakeTimerIsCalledOnItsWorker_Then_TheTaskRunsThere)
{
    static_assert(!hasMakeTimer<Thread>);

    this->bindCallingThread();
    Thread thread;
    JoinGuard guard{thread};
    std::promise<std::thread::id> ranOn;
    std::atomic<bool> onWorkerExecutor{false};
    thread.post([&thread, &ranOn, &onWorkerExecutor] {
        const std::shared_ptr<Executor>& executor = thread.executor();
        auto& slot = workerTimerSlot();
        slot.timer = executor->makeTimer(0ms, [&ranOn, &onWorkerExecutor, executor] {
            onWorkerExecutor.store(executor->isThisThread() && Executor::thisThread() == executor);
            ranOn.set_value(std::this_thread::get_id());
            return false;
        });
        slot.timer->start();
    });

    EXPECT_NE(ranOn.get_future().get(), std::this_thread::get_id());
    EXPECT_TRUE(onWorkerExecutor.load());
    guard.join();
}

// AS-TM-027
TYPED_TEST_P(TimerSuiteTest, Given_Thread_When_ConstructIsCalledOnItsWorker_Then_TheTaskRunsThere)
{
    this->bindCallingThread();
    Thread thread;
    JoinGuard guard{thread};
    std::promise<std::thread::id> ranOn;
    std::atomic<bool> onWorkerExecutor{false};
    thread.post([&thread, &ranOn, &onWorkerExecutor] {
        const std::shared_ptr<Executor>& executor = thread.executor();
        auto& slot = workerTimerSlot();
        slot.timer = Timer::construct(0ms, [&ranOn, &onWorkerExecutor, executor] {
            onWorkerExecutor.store(executor->isThisThread() && Executor::thisThread() == executor);
            ranOn.set_value(std::this_thread::get_id());
            return false;
        });
        slot.timer->start();
    });

    EXPECT_NE(ranOn.get_future().get(), std::this_thread::get_id());
    EXPECT_TRUE(onWorkerExecutor.load());
    guard.join();
}

// AS-TM-029, AS-TH-005, AS-TM-028
TYPED_TEST_P(TimerSuiteTest, Given_ArmedTimerOnAThread_When_Joined_Then_ThePendingTaskIsDroppedWithoutWaiting)
{
    this->bindCallingThread();
    const auto observation = std::make_shared<WorkerTimerObservation>();
    const auto taskDestroyed = std::make_shared<std::atomic<bool>>(false);
    {
        Thread thread;
        JoinGuard guard{thread};
        // An hour, so a join that waited out the interval would not return.
        thread.post([&thread, observation, taskDestroyed] {
            const std::shared_ptr<Executor>& executor = thread.executor();
            auto& slot = workerTimerSlot();
            slot.observation = observation;
            slot.taskDestroyed = taskDestroyed;
            slot.timer = executor->makeTimer(1h, [observation, taskDestroyed, life = TaskLifetime{taskDestroyed}] {
                (void)life;
                observation->runs.fetch_add(1);
                return false;
            });
            slot.timer->start();
            observation->runningBeforeJoin.store(slot.timer->isRunning());
        });
        guard.join();
    }

    EXPECT_TRUE(observation->runningBeforeJoin.load());
    EXPECT_TRUE(observation->recorded.load());
    EXPECT_FALSE(observation->runningAfterDiscard.load());
    EXPECT_EQ(observation->runs.load(), 0);
    EXPECT_TRUE(observation->taskAliveAfterDiscard.load());
    EXPECT_TRUE(taskDestroyed->load());
}

REGISTER_TYPED_TEST_SUITE_P(TimerSuiteTest, Given_TimerOnAHeldExecutor_When_TimePassesWithoutStart_Then_ItStaysIdleAndQueuesNothing,
                            Given_ConstructAndMakeTimer_When_NeitherIsStarted_Then_BothAreTheSameIdleTimer,
                            Given_IdleTimer_When_StartedBeforeTheExecutorRuns_Then_AFalseTaskRunsOnceOnItsThread,
                            Given_NegativeInterval_When_TheTimerIsConstructed_Then_ItBecomesZeroAndIsLoggedAtWarn,
                            Given_ZeroInterval_When_Started_Then_ItIsDueOnTheNextPollAndDoesNotRunInline,
                            Given_IntervalThatOverflowsTheClock_When_Started_Then_ItIsNotDueUntilTheSaturatedTime,
                            Given_ArmedTimer_When_DestroyedBeforeItFires_Then_TheTaskNeverRunsAndItsCapturesAreReleased,
                            Given_DelayedPostAndAnArmedTimer_When_TheTimerIsDestroyed_Then_ThePostStillRuns,
                            Given_RepeatingTimer_When_TheLoopRunsAnArmLate_Then_TheNextDueStaysFiredDuePlusInterval,
                            Given_RunningTimer_When_Stopped_Then_ALaterPollDoesNotRunTheTask,
                            Given_StoppedTimer_When_StoppedAgain_Then_NothingChanges,
                            Given_DelayedPostAndARunningTimer_When_TheTimerIsStopped_Then_ThePostStillRuns,
                            Given_RunningTimer_When_StartedAgain_Then_OnlyTheNewDueFires,
                            Given_RunningTimer_When_RestartedPastTheClockLimit_Then_OnlyTheSaturatedDueFires,
                            Given_RepeatingTimer_When_TheNextDueWouldOverflow_Then_ItSaturatesAtTheClockLimit,
                            Given_Timer_When_RemainingTimeIsRead_Then_ItFollowsTheExecutorClockAndClampsAtZero,
                            Given_RepeatingTimer_When_ItsTaskRuns_Then_RemainingTimeIsZeroUntilTheNextDue,
                            Given_RepeatingZeroInterval_When_Polled_Then_EachPollRunsOneTask,
                            Given_StoppedTimer_When_SetInterval_Then_TheNextStartArmsThatInterval,
                            Given_StoppedTimer_When_SetIntervalIsNegative_Then_ItBecomesZeroAndIsLoggedAtWarn,
                            Given_StoppedTimer_When_SetTask_Then_TheNextRunInvokesTheNewTaskAndReleasesThePreviousCaptures,
                            Given_RunningTimer_When_SetIntervalOrSetTask_Then_CheckReportsErrorAndTheTimerStaysUnchanged,
                            Given_RepeatingTimer_When_TheTaskCallsStop_Then_ItDoesNotRunAgain,
                            Given_TaskThatCallsStop_When_SetTask_Then_OldCapturesLiveUntilReturnAndTheNextPollRunsTheNewTask,
                            Given_TaskThatStops_When_StopIsCalledAgain_Then_TheSecondStopChangesNothing,
                            Given_OneShotTask_When_ItCallsStart_Then_TheNextRunWaitsUntilFiredDuePlusInterval,
                            Given_TaskThatStartsItself_When_TheNextDueIsAlreadyPast_Then_TheNextPollRunsItOnce,
                            Given_TaskThatStartsAndStops_When_TheLastCallIsStop_Then_ItDoesNotRunAgain,
                            Given_TaskThatTogglesStartAndStop_When_TheLastCallIsStart_Then_OneLaterRunIsPending,
                            Given_RepeatingTask_When_ItEndsOnStart_Then_TheNextDueFiresOnce,
                            Given_RepeatingTimer_When_TheClockJumpsPastSeveralIntervals_Then_EachPollRunsOneMissedRunInOrder,
                            Given_RepeatingZeroInterval_When_RunUntilTheTaskReturnsFalse_Then_ItDoesNotRunAgain,
                            Given_RepeatingZeroInterval_When_RunUntilTheTaskCallsStop_Then_ItDoesNotRunAgain,
                            Given_RepeatingZeroInterval_When_TheExecutorStops_Then_TheTimerStaysRunningAndALaterPollRunsIt,
                            Given_DelayedPostThenATimer_When_BothAreDueTogether_Then_ThePostRunsFirst,
                            Given_TimerThenADelayedPost_When_BothAreDueTogether_Then_TheTimerRunsFirst,
                            Given_TwoTimers_When_BothAreDueTogether_Then_TheyRunInTheOrderTheyWereStarted,
                            Given_ClockJump_When_ADelayedPostIsAlsoDue_Then_PollRunsThatPostAndOneTimerRun,
                            Given_RepeatingTimer_When_EachRunIsPolledAtItsDueTime_Then_QueueWaitIsNotWarned,
                            Given_Timer_When_RunLaterThanTheQueueLimit_Then_QueueWaitIsWarned,
                            Given_ArmedTimer_When_StoppedOrDestroyedBeforeItFires_Then_ItDoesNotWarn,
                            Given_TimerTask_When_ItRunsLongerThanTheExecutionLimit_Then_ExecutionIsWarned,
                            Given_TimerFromConstruct_When_Started_Then_ItRunsOnlyOnTheCallingThreadsExecutor,
                            Given_CreatingThread_When_MethodsAreCalledBeforeTheExecutorRuns_Then_TheyDoNotAbort,
                            Given_TimerTaskThatThrows_When_Polled_Then_TheHandlerRunsAndTheTimerStops,
                            Given_TimerTaskThatStartsThenThrows_When_Polled_Then_ItDoesNotRunAgain,
                            Given_HandlerThatThrows_When_ATimerArmIsPending_Then_TheDiscardLeavesItStopped,
                            Given_Thread_When_MakeTimerIsCalledOnItsWorker_Then_TheTaskRunsThere,
                            Given_Thread_When_ConstructIsCalledOnItsWorker_Then_TheTaskRunsThere,
                            Given_ArmedTimerOnAThread_When_Joined_Then_ThePendingTaskIsDroppedWithoutWaiting);

// AS-TM-017
TYPED_TEST_P(TimerSuiteDeathTest, Given_RunningTimer_When_TheTaskDestroysIt_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            std::unique_ptr<Timer> timer;
            timer = executor->makeTimer(0ms, [&timer] {
                timer.reset();
                return false;
            });
            timer->start();
            std::ignore = executor->poll();
        },
        ::testing::KilledBySignal(SIGABRT), "Timer destroyed from inside its task");
}

// AS-TM-017
TYPED_TEST_P(TimerSuiteDeathTest, Given_TaskThatCallsStop_When_ItDestroysTheTimer_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            std::unique_ptr<Timer> timer;
            timer = executor->makeTimer(0ms, [&timer] {
                timer->stop();
                timer.reset();
                return true;
            });
            timer->start();
            std::ignore = executor->poll();
        },
        ::testing::KilledBySignal(SIGABRT), "Timer destroyed from inside its task");
}

// AS-TM-017
TYPED_TEST_P(TimerSuiteDeathTest, Given_TaskThatCallsStart_When_ItDestroysTheTimer_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            std::unique_ptr<Timer> timer;
            timer = executor->makeTimer(0ms, [&timer] {
                timer->start();
                timer.reset();
                return false;
            });
            timer->start();
            std::ignore = executor->poll();
        },
        ::testing::KilledBySignal(SIGABRT), "Timer destroyed from inside its task");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_Timer_When_IntervalIsReadFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { std::ignore = timer->interval(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::interval\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_TimerFromConstruct_When_IsRunningIsCalledFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->bindCallingThread();
            const auto timer = Timer::construct(100ms, [] { return false; });
            callFromAnotherThread([&timer] { std::ignore = timer->isRunning(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::isRunning\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_Timer_When_StartIsCalledFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { timer->start(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::start\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_StoppedTimer_When_StopIsCalledFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { timer->stop(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::stop\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_StoppedTimer_When_SetIntervalIsCalledFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { timer->setInterval(5ms); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::setInterval\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_StoppedTimer_When_SetTaskIsCalledFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { timer->setTask([] { return false; }); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::setTask\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_Timer_When_IsRunningIsCalledFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { std::ignore = timer->isRunning(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::isRunning\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_Timer_When_RemainingTimeIsReadFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            const auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { std::ignore = timer->remainingTime(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer::remainingTime\\(\\) called from a thread other than the one that created it");
}

// AS-TM-028
TYPED_TEST_P(TimerSuiteDeathTest, Given_Timer_When_DestroyedFromAnotherThread_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            auto executor = this->makeExecutor();
            auto timer = executor->makeTimer(100ms, [] { return false; });
            callFromAnotherThread([&timer] { timer.reset(); });
        },
        ::testing::KilledBySignal(SIGABRT), "Timer destroyed from a thread other than the one that created it");
}

REGISTER_TYPED_TEST_SUITE_P(TimerSuiteDeathTest, Given_RunningTimer_When_TheTaskDestroysIt_Then_ProcessAborts,
                            Given_TaskThatCallsStop_When_ItDestroysTheTimer_Then_ProcessAborts,
                            Given_TaskThatCallsStart_When_ItDestroysTheTimer_Then_ProcessAborts,
                            Given_Timer_When_IntervalIsReadFromAnotherThread_Then_ProcessAborts,
                            Given_TimerFromConstruct_When_IsRunningIsCalledFromAnotherThread_Then_ProcessAborts,
                            Given_Timer_When_StartIsCalledFromAnotherThread_Then_ProcessAborts,
                            Given_StoppedTimer_When_StopIsCalledFromAnotherThread_Then_ProcessAborts,
                            Given_StoppedTimer_When_SetIntervalIsCalledFromAnotherThread_Then_ProcessAborts,
                            Given_StoppedTimer_When_SetTaskIsCalledFromAnotherThread_Then_ProcessAborts,
                            Given_Timer_When_IsRunningIsCalledFromAnotherThread_Then_ProcessAborts,
                            Given_Timer_When_RemainingTimeIsReadFromAnotherThread_Then_ProcessAborts,
                            Given_Timer_When_DestroyedFromAnotherThread_Then_ProcessAborts);

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace as::testing_support

/// Instantiates the timer suite for `Types`, with `Prefix` in the test names. Use it at namespace scope.
#define AS_INSTANTIATE_TIMER_SUITE(Prefix, Types)                                                                                          \
    namespace as::testing_support {                                                                                                        \
    INSTANTIATE_TYPED_TEST_SUITE_P(Prefix, TimerSuiteTest, Types);                                                                         \
    INSTANTIATE_TYPED_TEST_SUITE_P(Prefix, TimerSuiteDeathTest, Types);                                                                    \
    }                                                                                                                                      \
    static_assert(true, "require a semicolon")
