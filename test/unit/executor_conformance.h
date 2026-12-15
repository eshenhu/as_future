// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/executor.h"
#include "as/log/log.h"
#include "recording_sink.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <exception>
#include <future>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

/// The conformance suite of the `Executor` contract (`docs/spec.md`, area `EX`), written against the interface only.
///
/// Every executor instantiates it once, in its own test binary:
///
///     AS_INSTANTIATE_EXECUTOR_CONFORMANCE(EventLoop, as::EventLoop);
///
/// An executor that cannot be default-constructed specialises `ExecutorConformanceTraits`.
namespace as::testing_support {

/// Creates the executor under test. Specialise it for an executor that needs constructor arguments.
template<typename ExecutorType>
struct ExecutorConformanceTraits
{
    static std::shared_ptr<Executor> make()
    {
        return std::make_shared<ExecutorType>();
    }
};

template<typename ExecutorType>
class ExecutorConformanceTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        installStderrTestSink();
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
    }

    Executor& executor()
    {
        return *m_executor;
    }

private:
    std::shared_ptr<Executor> m_executor = ExecutorConformanceTraits<ExecutorType>::make();
};

template<typename ExecutorType>
class ExecutorConformanceDeathTest : public ExecutorConformanceTest<ExecutorType>
{};

/// True if `T` has a member for I/O watches or Linux signals. The executor contract has neither. POSIX signals are the
/// optional SignalCapable interface (AS-PS-002), which an executor implements besides Executor, so
/// `setSignalHandlers` is allowed on a concrete executor and checked in posix_signal_test.cpp.
template<typename T>
concept HasIoWatchOrSignalMembers = requires { &T::makeIoWatch; } || requires { &T::appendSignalHandlers; };

/// True if `T` has `setSignalHandlers`, which only the optional SignalCapable interface declares.
template<typename T>
concept HasSetSignalHandlers = requires { &T::setSignalHandlers; };

/// True if `T` can create a timer. `as::Timer` is part of the executor contract.
template<typename T>
concept HasMakeTimer = requires { &T::makeTimer; };

TYPED_TEST_SUITE_P(ExecutorConformanceTest);
TYPED_TEST_SUITE_P(ExecutorConformanceDeathTest);

// TYPED_TEST_P declares a class named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-EX-003
TYPED_TEST_P(ExecutorConformanceTest, Given_ImmediateTasks_When_Polled_Then_TheyRunInPostOrder)
{
    std::vector<int> order;
    this->executor().post([&order] { order.push_back(1); });
    this->executor().post([&order] { order.push_back(2); });
    this->executor().post([&order] { order.push_back(3); });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

// AS-EX-009
TYPED_TEST_P(ExecutorConformanceTest, Given_NoTask_When_Polled_Then_ItReturnsFalse)
{
    EXPECT_FALSE(this->executor().poll());
}

// AS-EX-009
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskThatPostsAnother_When_Polled_Then_OnlyTheTaskPostedBeforeTheCallRuns)
{
    int runs = 0;
    this->executor().post([this, &runs] {
        ++runs;
        this->executor().post([&runs] { ++runs; });
    });

    EXPECT_TRUE(this->executor().poll());
    EXPECT_EQ(runs, 1);

    EXPECT_TRUE(this->executor().poll());
    EXPECT_EQ(runs, 2);
}

// AS-EX-004, AS-EX-009
TYPED_TEST_P(ExecutorConformanceTest, Given_DelayedTaskNotYetDue_When_Polled_Then_ItDoesNotRunAndPollDoesNotWait)
{
    bool ran = false;
    this->executor().post(std::chrono::hours{1}, [&ran] { ran = true; });

    EXPECT_FALSE(this->executor().poll());
    EXPECT_FALSE(ran);
}

// AS-EX-004
TYPED_TEST_P(ExecutorConformanceTest, Given_NegativeDelay_When_Polled_Then_ItIsTruncatedToZeroAndKeepsPostOrder)
{
    std::vector<int> order;
    this->executor().post([&order] { order.push_back(1); });
    this->executor().post(-std::chrono::hours{1}, [&order] { order.push_back(2); });
    this->executor().post(Executor::Delay::min(), [&order] { order.push_back(3); });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

// AS-EX-004
TYPED_TEST_P(ExecutorConformanceTest, Given_HugeDelay_When_Polled_Then_TheDueTimeDoesNotOverflowAndTheTaskIsNotDue)
{
    bool ran = false;
    this->executor().post(Executor::Delay::max(), [&ran] { ran = true; });

    EXPECT_FALSE(this->executor().poll());
    EXPECT_FALSE(ran);
}

// AS-EX-005
TYPED_TEST_P(ExecutorConformanceTest, Given_SuccessiveCalls_When_ReadingNow_Then_TheValueNeverDecreases)
{
    auto previous = this->executor().now();
    for (int i = 0; i < 1000; ++i) {
        const auto current = this->executor().now();
        EXPECT_GE(current, previous);
        previous = current;
    }
}

// AS-EX-006, AS-EX-007
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskThatStopsWithAnExitCode_When_Run_Then_RunReturnsThatExitCode)
{
    this->executor().post([this] { this->executor().stop(5); });

    EXPECT_EQ(this->executor().run(), 5);
}

// AS-EX-007
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskThatStopsWithoutAnExitCode_When_Run_Then_RunReturnsZero)
{
    this->executor().post([this] { this->executor().stop(); });

    EXPECT_EQ(this->executor().run(), 0);
}

// AS-EX-007, AS-EX-008
TYPED_TEST_P(ExecutorConformanceTest, Given_StopBeforeRun_When_Run_Then_TheStopIsANoOpAndQueuedTasksRun)
{
    bool ran = false;
    this->executor().stop(9);
    this->executor().post([&ran] { ran = true; });
    this->executor().post([this] { this->executor().stop(3); });

    EXPECT_EQ(this->executor().run(), 3);
    EXPECT_TRUE(ran);
}

// AS-EX-008
TYPED_TEST_P(ExecutorConformanceTest, Given_TasksQueuedBehindAStop_When_RunReturns_Then_TheyAreKeptForTheNextPoll)
{
    std::vector<int> order;
    this->executor().post([this] { this->executor().stop(); });
    this->executor().post([&order] { order.push_back(1); });
    this->executor().post([&order] { order.push_back(2); });

    EXPECT_EQ(this->executor().run(), 0);
    EXPECT_TRUE(order.empty());

    EXPECT_TRUE(this->executor().poll());
    EXPECT_EQ(order, (std::vector<int>{1, 2}));
}

// AS-EX-008
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskThatStopsDuringPoll_When_PollReturns_Then_TheRemainingTasksAreKept)
{
    bool ran = false;
    this->executor().post([this] { this->executor().stop(); });
    this->executor().post([&ran] { ran = true; });

    EXPECT_TRUE(this->executor().poll());
    EXPECT_FALSE(ran);

    EXPECT_TRUE(this->executor().poll());
    EXPECT_TRUE(ran);
}

// AS-EX-007, AS-EX-010
TYPED_TEST_P(ExecutorConformanceTest, Given_WaitingRun_When_AnotherThreadStops_Then_RunWakesUpAndReturnsTheExitCode)
{
    Executor& executor = this->executor();
    std::promise<void> started;
    const std::jthread stopper([&executor, running = started.get_future()] {
        running.wait();
        executor.stop(7);
    });
    executor.post([&started] { started.set_value(); });

    EXPECT_EQ(executor.run(), 7);
}

// AS-EX-004
TYPED_TEST_P(ExecutorConformanceTest, Given_DelayedTask_When_Run_Then_ItRunsNoEarlierThanNowPlusDelay)
{
    constexpr Executor::Delay delay{20};
    const auto postedAt = this->executor().now();
    std::chrono::milliseconds ranAt{};
    this->executor().post(delay, [this, &ranAt] {
        ranAt = this->executor().now();
        this->executor().stop();
    });

    EXPECT_EQ(this->executor().run(), 0);

    EXPECT_GE(ranAt, postedAt + delay);
}

// AS-EX-004
TYPED_TEST_P(ExecutorConformanceTest, Given_DelayedTasksWithTheSameDelay_When_Run_Then_TheyRunInPostOrder)
{
    constexpr Executor::Delay delay{5};
    std::vector<int> order;
    this->executor().post(delay, [&order] { order.push_back(1); });
    this->executor().post(delay, [&order] { order.push_back(2); });
    this->executor().post(delay, [this, &order] {
        order.push_back(3);
        this->executor().stop();
    });

    EXPECT_EQ(this->executor().run(), 0);

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

// AS-EX-004
TYPED_TEST_P(ExecutorConformanceTest, Given_OnlyATaskWithAHugeDelay_When_AnotherThreadStops_Then_RunReturnsWithoutRunningIt)
{
    Executor& executor = this->executor();
    bool ran = false;
    std::promise<void> started;
    const std::jthread stopper([&executor, running = started.get_future()] {
        running.wait();
        executor.stop(4);
    });
    executor.post(Executor::Delay::max(), [&ran] { ran = true; });
    executor.post([&started] { started.set_value(); });

    EXPECT_EQ(executor.run(), 4);
    EXPECT_FALSE(ran);
}

// AS-EX-001, AS-EX-002, AS-EX-003, AS-EX-010
TYPED_TEST_P(ExecutorConformanceTest, Given_TasksPostedFromSeveralThreads_When_Run_Then_AllRunOneAtATimeOnTheRunningThread)
{
    constexpr int posterCount = 4;
    constexpr int tasksPerPoster = 100;
    Executor& executor = this->executor();
    const auto runningThread = std::this_thread::get_id();
    std::vector<std::vector<int>> seen(posterCount);
    int active = 0;
    bool overlapped = false;
    bool onOtherThread = false;

    const std::jthread coordinator([&] {
        std::vector<std::jthread> posters;
        posters.reserve(posterCount);
        for (int poster = 0; poster < posterCount; ++poster) {
            posters.emplace_back([&, poster] {
                for (int i = 0; i < tasksPerPoster; ++i) {
                    executor.post([&, poster, i] {
                        overlapped = overlapped || ++active != 1;
                        onOtherThread = onOtherThread || std::this_thread::get_id() != runningThread;
                        seen.at(static_cast<std::size_t>(poster)).push_back(i);
                        --active;
                    });
                }
            });
        }
        posters.clear();
        executor.post([&executor] { executor.stop(); });
    });

    EXPECT_EQ(executor.run(), 0);

    EXPECT_FALSE(overlapped);
    EXPECT_FALSE(onOtherThread);
    std::vector<int> expected(tasksPerPoster);
    std::iota(expected.begin(), expected.end(), 0);
    for (const auto& tasks : seen) {
        EXPECT_EQ(tasks, expected);
    }
}

// AS-EX-014
TYPED_TEST_P(ExecutorConformanceTest, Given_ExecutorNotRunning_When_CheckingIsThisThread_Then_ItIsFalse)
{
    EXPECT_FALSE(this->executor().isThisThread());
}

// AS-EX-014
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskRunByRun_When_CheckingIsThisThread_Then_ItIsTrueUntilRunReturns)
{
    bool insideTask = false;
    this->executor().post([this, &insideTask] {
        insideTask = this->executor().isThisThread();
        this->executor().stop();
    });

    EXPECT_EQ(this->executor().run(), 0);

    EXPECT_TRUE(insideTask);
    EXPECT_FALSE(this->executor().isThisThread());
}

// AS-EX-009, AS-EX-014
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskRunByPoll_When_CheckingIsThisThread_Then_ItIsTrueUntilPollReturns)
{
    bool insideTask = false;
    this->executor().post([this, &insideTask] { insideTask = this->executor().isThisThread(); });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_TRUE(insideTask);
    EXPECT_FALSE(this->executor().isThisThread());
}

// AS-EX-010, AS-EX-014
TYPED_TEST_P(ExecutorConformanceTest, Given_RunningExecutor_When_AnotherThreadChecksIsThisThread_Then_ItIsFalse)
{
    Executor& executor = this->executor();
    bool onOtherThread = true;
    std::promise<void> started;
    std::jthread observer([&executor, &onOtherThread, running = started.get_future()] {
        running.wait();
        onOtherThread = executor.isThisThread();
        executor.stop();
    });
    executor.post([&started] { started.set_value(); });

    EXPECT_EQ(executor.run(), 0);
    observer.join();

    EXPECT_FALSE(onOtherThread);
}

// AS-EX-022
TYPED_TEST_P(ExecutorConformanceTest, Given_ExecutorNotRunning_When_CheckingIsRunning_Then_ItIsFalse)
{
    EXPECT_FALSE(this->executor().isRunning());
}

// AS-EX-022
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskRunByRun_When_CheckingIsRunning_Then_ItIsTrueUntilRunReturns)
{
    bool insideTask = false;
    this->executor().post([this, &insideTask] {
        insideTask = this->executor().isRunning();
        this->executor().stop();
    });

    EXPECT_EQ(this->executor().run(), 0);

    EXPECT_TRUE(insideTask);
    EXPECT_FALSE(this->executor().isRunning());
}

// AS-EX-022
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskRunByPoll_When_CheckingIsRunning_Then_ItIsTrueUntilPollReturns)
{
    bool insideTask = false;
    this->executor().post([this, &insideTask] { insideTask = this->executor().isRunning(); });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_TRUE(insideTask);
    EXPECT_FALSE(this->executor().isRunning());
}

// AS-EX-010, AS-EX-022
TYPED_TEST_P(ExecutorConformanceTest, Given_RunningExecutor_When_AnotherThreadChecksIsRunning_Then_ItIsTrue)
{
    Executor& executor = this->executor();
    bool seenRunning = false;
    std::promise<void> started;
    std::jthread observer([&executor, &seenRunning, running = started.get_future()] {
        running.wait();
        seenRunning = executor.isRunning();
        executor.stop();
    });
    executor.post([&started] { started.set_value(); });

    EXPECT_EQ(executor.run(), 0);
    observer.join();

    EXPECT_TRUE(seenRunning);
}

// AS-EX-022, AS-EX-014
TYPED_TEST_P(ExecutorConformanceTest, Given_IsThisThreadTrue_When_CheckingIsRunning_Then_ItIsTrue)
{
    bool impliesRunning = false;
    this->executor().post([this, &impliesRunning] {
        impliesRunning = this->executor().isThisThread() && this->executor().isRunning();
        this->executor().stop();
    });

    EXPECT_EQ(this->executor().run(), 0);

    EXPECT_TRUE(impliesRunning);
}

// AS-EX-011
TYPED_TEST_P(ExecutorConformanceTest, Given_SharedPtr_When_DeleteLaterInATask_Then_ItIsNullAtOnceAndTheObjectDiesAfterTheTask)
{
    std::weak_ptr<int> observed;
    bool nullAtOnce = false;
    bool aliveUntilTaskEnd = false;
    this->executor().post([&, this] {
        auto owned = std::make_shared<int>(1);
        observed = owned;
        this->executor().deleteLater(owned);
        nullAtOnce = owned == nullptr;
        aliveUntilTaskEnd = !observed.expired();
    });

    EXPECT_TRUE(this->executor().poll());
    EXPECT_TRUE(nullAtOnce);
    EXPECT_TRUE(aliveUntilTaskEnd);

    EXPECT_TRUE(this->executor().poll());
    EXPECT_TRUE(observed.expired());
}

// AS-EX-011
TYPED_TEST_P(ExecutorConformanceTest, Given_UniquePtr_When_DeleteLaterInATask_Then_ItIsNullAtOnceAndTheObjectDiesAfterTheTask)
{
    struct Flagged
    {
        bool* destroyed;
        Flagged(const Flagged&) = delete;
        Flagged& operator=(const Flagged&) = delete;
        Flagged(Flagged&&) = delete;
        Flagged& operator=(Flagged&&) = delete;
        explicit Flagged(bool* flag)
            : destroyed{flag}
        {}
        ~Flagged()
        {
            *destroyed = true;
        }
    };

    bool destroyed = false;
    bool nullAtOnce = false;
    bool aliveUntilTaskEnd = false;
    this->executor().post([&, this] {
        auto owned = std::make_unique<Flagged>(&destroyed);
        this->executor().deleteLater(owned);
        nullAtOnce = owned == nullptr;
        aliveUntilTaskEnd = !destroyed;
    });

    EXPECT_TRUE(this->executor().poll());
    EXPECT_TRUE(nullAtOnce);
    EXPECT_TRUE(aliveUntilTaskEnd);

    EXPECT_TRUE(this->executor().poll());
    EXPECT_TRUE(destroyed);
}

// AS-EX-013
TYPED_TEST_P(ExecutorConformanceTest, Given_DefaultHandler_When_ATaskThrowsDuringRun_Then_RunRethrowsIt)
{
    this->executor().post([] { throw std::runtime_error{"task failed"}; });

    EXPECT_THROW(std::ignore = this->executor().run(), std::runtime_error);
}

// AS-EX-009, AS-EX-013
TYPED_TEST_P(ExecutorConformanceTest, Given_DefaultHandler_When_ATaskThrowsDuringPoll_Then_PollRethrowsIt)
{
    this->executor().post([] { throw std::runtime_error{"task failed"}; });

    EXPECT_THROW(std::ignore = this->executor().poll(), std::runtime_error);
}

// AS-EX-015, AS-EX-016
TYPED_TEST_P(ExecutorConformanceTest, Given_HandlerThatReturns_When_ATaskThrowsDuringRun_Then_ItGetsTheExceptionAndTheNextTaskRuns)
{
    const auto runningThread = std::this_thread::get_id();
    std::string handled;
    std::thread::id handledOn;
    bool nextRan = false;
    this->executor().setExceptionHandler([&](const std::exception_ptr& error) {
        handledOn = std::this_thread::get_id();
        try {
            std::rethrow_exception(error);
        } catch (const std::runtime_error& e) {
            handled = e.what();
        }
    });
    this->executor().post([] { throw std::runtime_error{"task failed"}; });
    this->executor().post([this, &nextRan] {
        nextRan = true;
        this->executor().stop(2);
    });

    EXPECT_EQ(this->executor().run(), 2);

    EXPECT_EQ(handled, "task failed");
    EXPECT_EQ(handledOn, runningThread);
    EXPECT_TRUE(nextRan);
}

// AS-EX-016
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskThatThrows_When_Polled_Then_TheExceptionIsLoggedAtErrorUnderAsftBeforeTheHandlerRuns)
{
    const auto sink = std::make_shared<RecordingSink>();
    as::log::setSink(sink);
    std::vector<LoggedMessage> loggedBeforeHandler;
    this->executor().setExceptionHandler([&](const std::exception_ptr& /*error*/) { loggedBeforeHandler = sink->messages(); });
    this->executor().post([] { throw std::runtime_error{"disk on fire"}; });

    EXPECT_TRUE(this->executor().poll());

    ASSERT_EQ(loggedBeforeHandler.size(), 1U);
    EXPECT_EQ(loggedBeforeHandler.front().contextId, "ASFT");
    EXPECT_EQ(loggedBeforeHandler.front().level, as::log::Level::Error);
    EXPECT_NE(loggedBeforeHandler.front().text.find("disk on fire"), std::string::npos);
}

// AS-EX-016
TYPED_TEST_P(ExecutorConformanceTest, Given_TaskThatThrowsANonStandardException_When_Polled_Then_ItIsLoggedAtErrorUnderAsft)
{
    const auto sink = std::make_shared<RecordingSink>();
    as::log::setSink(sink);
    bool handled = false;
    this->executor().setExceptionHandler([&handled](const std::exception_ptr& /*error*/) { handled = true; });
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): client code may throw any type, which is what this test covers.
    this->executor().post([] { throw 42; });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_TRUE(handled);
    const auto messages = sink->messages();
    ASSERT_EQ(messages.size(), 1U);
    EXPECT_EQ(messages.front().contextId, "ASFT");
    EXPECT_EQ(messages.front().level, as::log::Level::Error);
}

// AS-EX-009, AS-EX-015
TYPED_TEST_P(ExecutorConformanceTest, Given_HandlerThatReturns_When_ATaskThrowsDuringPoll_Then_TheNextTaskRuns)
{
    int handledCount = 0;
    bool nextRan = false;
    this->executor().setExceptionHandler([&handledCount](const std::exception_ptr& /*error*/) { ++handledCount; });
    this->executor().post([] { throw std::runtime_error{"task failed"}; });
    this->executor().post([&nextRan] { nextRan = true; });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_EQ(handledCount, 1);
    EXPECT_TRUE(nextRan);
}

// AS-EX-017, AS-EX-018
TYPED_TEST_P(ExecutorConformanceTest, Given_HandlerThatThrows_When_ATaskThrowsDuringRun_Then_RunRethrowsAndTheQueueIsDiscarded)
{
    constexpr Executor::Delay shortDelay{1};
    constexpr Executor::Delay longerDelay{20};
    bool discardedImmediateRan = false;
    bool discardedDelayedRan = false;
    bool postedAfterwardsRan = false;
    this->executor().setExceptionHandler([](const std::exception_ptr& /*error*/) { throw std::logic_error{"handler gave up"}; });
    this->executor().post([] { throw std::runtime_error{"task failed"}; });
    this->executor().post([&discardedImmediateRan] { discardedImmediateRan = true; });
    this->executor().post(shortDelay, [&discardedDelayedRan] { discardedDelayedRan = true; });

    EXPECT_THROW(std::ignore = this->executor().run(), std::logic_error);
    EXPECT_FALSE(this->executor().isThisThread());

    this->executor().post([&postedAfterwardsRan] { postedAfterwardsRan = true; });
    this->executor().post(longerDelay, [this] { this->executor().stop(6); });
    EXPECT_EQ(this->executor().run(), 6);
    EXPECT_TRUE(postedAfterwardsRan);
    EXPECT_FALSE(discardedImmediateRan);
    EXPECT_FALSE(discardedDelayedRan);
}

// AS-EX-009, AS-EX-017, AS-EX-018
TYPED_TEST_P(ExecutorConformanceTest, Given_HandlerThatThrows_When_ATaskThrowsDuringPoll_Then_PollRethrowsAndTheQueueIsDiscarded)
{
    constexpr Executor::Delay shortDelay{1};
    constexpr Executor::Delay longerDelay{20};
    bool discardedImmediateRan = false;
    bool discardedDelayedRan = false;
    bool postedAfterwardsRan = false;
    this->executor().setExceptionHandler([](const std::exception_ptr& /*error*/) { throw std::logic_error{"handler gave up"}; });
    this->executor().post([] { throw std::runtime_error{"task failed"}; });
    this->executor().post([&discardedImmediateRan] { discardedImmediateRan = true; });
    this->executor().post(shortDelay, [&discardedDelayedRan] { discardedDelayedRan = true; });

    EXPECT_THROW(std::ignore = this->executor().poll(), std::logic_error);
    EXPECT_FALSE(this->executor().isThisThread());

    this->executor().post([&postedAfterwardsRan] { postedAfterwardsRan = true; });
    this->executor().post(longerDelay, [this] { this->executor().stop(6); });
    EXPECT_EQ(this->executor().run(), 6);
    EXPECT_TRUE(postedAfterwardsRan);
    EXPECT_FALSE(discardedImmediateRan);
    EXPECT_FALSE(discardedDelayedRan);
}

// AS-EX-012
TYPED_TEST_P(ExecutorConformanceTest, Given_MoveOnlyHandler_When_Set_Then_ItIsAcceptedAndCalled)
{
    auto calls = std::make_unique<int>(0);
    const int* const observed = calls.get();
    this->executor().setExceptionHandler([owned = std::move(calls)](const std::exception_ptr& /*error*/) { ++*owned; });
    this->executor().post([] { throw std::runtime_error{"task failed"}; });

    EXPECT_TRUE(this->executor().poll());

    EXPECT_EQ(*observed, 1);
}

// AS-EX-021
TYPED_TEST_P(ExecutorConformanceTest, Given_ExecutorContract_When_Inspected_Then_ItHasTimersButNoIoWatchesOrSignals)
{
    static_assert(HasMakeTimer<Executor>);
    static_assert(HasMakeTimer<TypeParam>);
    static_assert(!HasIoWatchOrSignalMembers<Executor>);
    static_assert(!HasIoWatchOrSignalMembers<TypeParam>);
    static_assert(!HasSetSignalHandlers<Executor>);
}

REGISTER_TYPED_TEST_SUITE_P(
    ExecutorConformanceTest, Given_ImmediateTasks_When_Polled_Then_TheyRunInPostOrder,
    Given_ExecutorNotRunning_When_CheckingIsThisThread_Then_ItIsFalse,
    Given_TaskRunByRun_When_CheckingIsThisThread_Then_ItIsTrueUntilRunReturns,
    Given_TaskRunByPoll_When_CheckingIsThisThread_Then_ItIsTrueUntilPollReturns,
    Given_RunningExecutor_When_AnotherThreadChecksIsThisThread_Then_ItIsFalse,
    Given_ExecutorNotRunning_When_CheckingIsRunning_Then_ItIsFalse, Given_TaskRunByRun_When_CheckingIsRunning_Then_ItIsTrueUntilRunReturns,
    Given_TaskRunByPoll_When_CheckingIsRunning_Then_ItIsTrueUntilPollReturns,
    Given_RunningExecutor_When_AnotherThreadChecksIsRunning_Then_ItIsTrue, Given_IsThisThreadTrue_When_CheckingIsRunning_Then_ItIsTrue,
    Given_SharedPtr_When_DeleteLaterInATask_Then_ItIsNullAtOnceAndTheObjectDiesAfterTheTask,
    Given_UniquePtr_When_DeleteLaterInATask_Then_ItIsNullAtOnceAndTheObjectDiesAfterTheTask,
    Given_ExecutorContract_When_Inspected_Then_ItHasTimersButNoIoWatchesOrSignals,
    Given_TaskThatStopsWithAnExitCode_When_Run_Then_RunReturnsThatExitCode,
    Given_TaskThatStopsWithoutAnExitCode_When_Run_Then_RunReturnsZero, Given_StopBeforeRun_When_Run_Then_TheStopIsANoOpAndQueuedTasksRun,
    Given_TasksQueuedBehindAStop_When_RunReturns_Then_TheyAreKeptForTheNextPoll,
    Given_TaskThatStopsDuringPoll_When_PollReturns_Then_TheRemainingTasksAreKept,
    Given_WaitingRun_When_AnotherThreadStops_Then_RunWakesUpAndReturnsTheExitCode,
    Given_DelayedTask_When_Run_Then_ItRunsNoEarlierThanNowPlusDelay, Given_DelayedTasksWithTheSameDelay_When_Run_Then_TheyRunInPostOrder,
    Given_OnlyATaskWithAHugeDelay_When_AnotherThreadStops_Then_RunReturnsWithoutRunningIt,
    Given_TasksPostedFromSeveralThreads_When_Run_Then_AllRunOneAtATimeOnTheRunningThread, Given_NoTask_When_Polled_Then_ItReturnsFalse,
    Given_TaskThatPostsAnother_When_Polled_Then_OnlyTheTaskPostedBeforeTheCallRuns,
    Given_DelayedTaskNotYetDue_When_Polled_Then_ItDoesNotRunAndPollDoesNotWait,
    Given_NegativeDelay_When_Polled_Then_ItIsTruncatedToZeroAndKeepsPostOrder,
    Given_HugeDelay_When_Polled_Then_TheDueTimeDoesNotOverflowAndTheTaskIsNotDue,
    Given_SuccessiveCalls_When_ReadingNow_Then_TheValueNeverDecreases, Given_DefaultHandler_When_ATaskThrowsDuringRun_Then_RunRethrowsIt,
    Given_DefaultHandler_When_ATaskThrowsDuringPoll_Then_PollRethrowsIt,
    Given_HandlerThatReturns_When_ATaskThrowsDuringRun_Then_ItGetsTheExceptionAndTheNextTaskRuns,
    Given_HandlerThatReturns_When_ATaskThrowsDuringPoll_Then_TheNextTaskRuns,
    Given_TaskThatThrows_When_Polled_Then_TheExceptionIsLoggedAtErrorUnderAsftBeforeTheHandlerRuns,
    Given_TaskThatThrowsANonStandardException_When_Polled_Then_ItIsLoggedAtErrorUnderAsft,
    Given_HandlerThatThrows_When_ATaskThrowsDuringRun_Then_RunRethrowsAndTheQueueIsDiscarded,
    Given_HandlerThatThrows_When_ATaskThrowsDuringPoll_Then_PollRethrowsAndTheQueueIsDiscarded,
    Given_MoveOnlyHandler_When_Set_Then_ItIsAcceptedAndCalled);

// AS-EX-006
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_TaskRunByRun_When_ItCallsRun_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->executor().post([this] { std::ignore = this->executor().run(); });
            std::ignore = this->executor().run();
        },
        ::testing::KilledBySignal(SIGABRT), "already running");
}

// AS-EX-006, AS-EX-009
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_TaskRunByRun_When_ItCallsPoll_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->executor().post([this] { std::ignore = this->executor().poll(); });
            std::ignore = this->executor().run();
        },
        ::testing::KilledBySignal(SIGABRT), "already running");
}

// AS-EX-009
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_TaskRunByPoll_When_ItCallsPoll_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->executor().post([this] { std::ignore = this->executor().poll(); });
            std::ignore = this->executor().poll();
        },
        ::testing::KilledBySignal(SIGABRT), "already running");
}

// AS-EX-006, AS-EX-009
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_TaskRunByPoll_When_ItCallsRun_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->executor().post([this] { std::ignore = this->executor().run(); });
            std::ignore = this->executor().poll();
        },
        ::testing::KilledBySignal(SIGABRT), "already running");
}

// AS-EX-012
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_TaskRunByRun_When_ItSetsTheExceptionHandler_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->executor().post([this] { this->executor().setExceptionHandler([](const std::exception_ptr& /*error*/) {}); });
            std::ignore = this->executor().run();
        },
        ::testing::KilledBySignal(SIGABRT), "setExceptionHandler\\(\\) called while the executor is running");
}

// AS-EX-009, AS-EX-012
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_TaskRunByPoll_When_ItSetsTheExceptionHandler_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            this->executor().post([this] { this->executor().setExceptionHandler([](const std::exception_ptr& /*error*/) {}); });
            std::ignore = this->executor().poll();
        },
        ::testing::KilledBySignal(SIGABRT), "setExceptionHandler\\(\\) called while the executor is running");
}

// AS-EX-012
TYPED_TEST_P(ExecutorConformanceDeathTest, Given_EmptyHandler_When_Set_Then_ProcessAborts)
{
    EXPECT_EXIT(this->executor().setExceptionHandler(nullptr), ::testing::KilledBySignal(SIGABRT),
                "setExceptionHandler\\(\\) called with an empty handler");
}

REGISTER_TYPED_TEST_SUITE_P(ExecutorConformanceDeathTest, Given_TaskRunByRun_When_ItCallsRun_Then_ProcessAborts,
                            Given_TaskRunByRun_When_ItCallsPoll_Then_ProcessAborts, Given_TaskRunByPoll_When_ItCallsPoll_Then_ProcessAborts,
                            Given_TaskRunByPoll_When_ItCallsRun_Then_ProcessAborts,
                            Given_TaskRunByRun_When_ItSetsTheExceptionHandler_Then_ProcessAborts,
                            Given_TaskRunByPoll_When_ItSetsTheExceptionHandler_Then_ProcessAborts,
                            Given_EmptyHandler_When_Set_Then_ProcessAborts);

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace as::testing_support

/// Instantiates the conformance suites for `ExecutorType`, with `Prefix` in the test names. Use it at namespace scope.
#define AS_INSTANTIATE_EXECUTOR_CONFORMANCE(Prefix, ExecutorType)                                                                          \
    namespace as::testing_support {                                                                                                        \
    INSTANTIATE_TYPED_TEST_SUITE_P(Prefix, ExecutorConformanceTest, ExecutorType);                                                         \
    INSTANTIATE_TYPED_TEST_SUITE_P(Prefix, ExecutorConformanceDeathTest, ExecutorType);                                                    \
    }                                                                                                                                      \
    static_assert(true, "require a semicolon")
