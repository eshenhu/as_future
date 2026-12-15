// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/event_loop.h"
#include "as/executor.h"
#include "as/testing/fixture.h"
#include "as/testing/test_executor.h"
#include "as/timer.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <future>
#include <memory>
#include <thread>
#include <tuple>
#include <vector>

namespace {

using namespace std::chrono_literals;

class ProcessEventsTest : public as::testing::Test
{};

class ProcessEventsDeathTest : public as::testing::Test
{
protected:
    void SetUp() override
    {
        as::testing::Test::SetUp();
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::testing_support::installStderrTestSink();
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
        as::testing::Test::TearDown();
    }
};

// The fixture check (TEST_F) declares classes named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

std::weak_ptr<as::Executor> executorOfEarlierTest;

// AS-TS-001, AS-TS-002
TEST_F(ProcessEventsTest, Given_FixtureTest_When_ItLeavesTimeAndTasksBehind_Then_TheNextTestStartsFresh_Part1)
{
    executorOfEarlierTest = as::Executor::thisThread();
    as::Executor::thisThread()->post(10s, [] {});
    as::Executor::thisThread()->post(10s, [] {});
    std::ignore = as::testing::processEvents(5s);

    EXPECT_EQ(as::Executor::thisThread()->now(), 5s);
}

// AS-TS-001, AS-TS-002
TEST_F(ProcessEventsTest, Given_FixtureTest_When_ItLeavesTimeAndTasksBehind_Then_TheNextTestStartsFresh_Part2)
{
    EXPECT_TRUE(executorOfEarlierTest.expired());
    const auto& executor = as::Executor::thisThread();
    EXPECT_EQ(executor->now(), 0ms);
    EXPECT_FALSE(executor->poll());
    EXPECT_EQ(as::testing::processEvents(100s), 0U);
    EXPECT_NE(dynamic_cast<as::testing::TestExecutor*>(executor.get()), nullptr);
}

// AS-TS-002
TEST_F(ProcessEventsTest, Given_RealTimePassing_When_NoStepIsGiven_Then_TheVirtualClockDoesNotMove)
{
    as::Executor::thisThread()->post([] {});

    std::this_thread::sleep_for(5ms);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(as::Executor::thisThread()->now(), 0ms);
}

// AS-TS-003
TEST_F(ProcessEventsTest, Given_TasksThatPostMoreTasks_When_ProcessEvents_Then_AllRunAndTheCountIsReturned)
{
    std::vector<int> order;
    auto& executor = *as::Executor::thisThread();
    executor.post([&] {
        order.push_back(1);
        executor.post([&] {
            order.push_back(3);
            executor.post([&] { order.push_back(4); });
        });
    });
    executor.post([&] { order.push_back(2); });

    EXPECT_EQ(as::testing::processEvents(), 4U);

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3, 4}));
}

// AS-TS-003
TEST_F(ProcessEventsTest, Given_DelayedTaskNotYetDue_When_ProcessEvents_Then_ItDoesNotRun)
{
    bool ran = false;
    as::Executor::thisThread()->post(1ms, [&ran] { ran = true; });

    EXPECT_EQ(as::testing::processEvents(), 0U);

    EXPECT_FALSE(ran);
    EXPECT_EQ(as::Executor::thisThread()->now(), 0ms);
}

// AS-TS-004
TEST_F(ProcessEventsTest, Given_StepThatPassesTheDueTime_When_ProcessEvents_Then_TheTaskRunsAndTimeEndsAtTheStep)
{
    bool ran = false;
    as::Executor::thisThread()->post(10ms, [&ran] { ran = true; });

    EXPECT_EQ(as::testing::processEvents(9ms), 0U);
    EXPECT_FALSE(ran);
    EXPECT_EQ(as::Executor::thisThread()->now(), 9ms);

    EXPECT_EQ(as::testing::processEvents(1ms), 1U);
    EXPECT_TRUE(ran);
    EXPECT_EQ(as::Executor::thisThread()->now(), 10ms);
}

// AS-TS-004
TEST_F(ProcessEventsTest, Given_DelayedTaskThatPostsADelayedTask_When_StepCoversBoth_Then_TimeIsTheDueTimeWhileEachRuns)
{
    auto& executor = *as::Executor::thisThread();
    std::vector<std::chrono::milliseconds> ranAt;
    executor.post(10ms, [&] {
        ranAt.push_back(executor.now());
        executor.post(5ms, [&] { ranAt.push_back(executor.now()); });
    });

    EXPECT_EQ(as::testing::processEvents(18ms), 2U);

    EXPECT_EQ(ranAt, (std::vector<std::chrono::milliseconds>{10ms, 15ms}));
    EXPECT_EQ(executor.now(), 18ms);
}

// AS-TS-004
TEST_F(ProcessEventsTest, Given_NegativeStep_When_ProcessEvents_Then_ItBehavesAsZeroAndTimeDoesNotGoBack)
{
    bool ran = false;
    as::Executor::thisThread()->post([&ran] { ran = true; });
    std::ignore = as::testing::processEvents(7ms);

    EXPECT_EQ(as::testing::processEvents(-5ms), 0U);

    EXPECT_TRUE(ran);
    EXPECT_EQ(as::Executor::thisThread()->now(), 7ms);
}

// AS-TS-004, AS-TM-032
TEST_F(ProcessEventsTest, Given_PeriodicTimer_When_StepPassesSeveralIntervals_Then_EveryMissedArmRunsInThatStep)
{
    auto& executor = *as::Executor::thisThread();
    std::vector<std::chrono::milliseconds> firedAt;
    const auto timer = executor.makeTimer(10ms, [&] {
        firedAt.push_back(executor.now());
        return true;
    });
    timer->start();

    EXPECT_EQ(as::testing::processEvents(35ms), 3U);

    EXPECT_EQ(firedAt, (std::vector<std::chrono::milliseconds>{10ms, 20ms, 30ms}));
    EXPECT_EQ(timer->remainingTime(), 5ms);
}

// AS-TS-005
TEST_F(ProcessEventsTest, Given_Predicate_When_ItBecomesTrue_Then_ProcessEventsReturnsBeforeTheNextTask)
{
    int runs = 0;
    for (int i = 0; i < 5; ++i) {
        as::Executor::thisThread()->post([&runs] { ++runs; });
    }

    EXPECT_EQ(as::testing::processEvents([&runs] { return runs == 2; }), 2U);

    EXPECT_EQ(runs, 2);
    EXPECT_EQ(as::testing::processEvents(), 3U);
}

// AS-TS-005
TEST_F(ProcessEventsTest, Given_StepAndPredicate_When_PredicateStopsEarly_Then_TimeStaysAtTheLastTask)
{
    auto& executor = *as::Executor::thisThread();
    int runs = 0;
    executor.post(10ms, [&runs] { ++runs; });
    executor.post(20ms, [&runs] { ++runs; });

    EXPECT_EQ(as::testing::processEvents(100ms, [&runs] { return runs == 1; }), 1U);

    EXPECT_EQ(executor.now(), 10ms);
    EXPECT_EQ(as::testing::processEvents(100ms), 1U);
    EXPECT_EQ(executor.now(), 110ms);
}

// AS-TS-005
TEST_F(ProcessEventsTest, Given_TaskThatCallsStopProcessEvents_When_ProcessEvents_Then_ItReturnsAfterThatTask)
{
    int runs = 0;
    as::Executor::thisThread()->post([&runs] {
        ++runs;
        as::testing::stopProcessEvents();
    });
    as::Executor::thisThread()->post([&runs] { ++runs; });

    EXPECT_EQ(as::testing::processEvents(), 1U);

    EXPECT_EQ(runs, 1);
    EXPECT_EQ(as::testing::processEvents(), 1U);
}

// AS-TS-005
TEST_F(ProcessEventsTest, Given_NoProcessEventsRunning_When_StopProcessEvents_Then_NothingHappens)
{
    as::testing::stopProcessEvents();
    bool ran = false;
    as::Executor::thisThread()->post([&ran] { ran = true; });

    EXPECT_EQ(as::testing::processEvents(), 1U);

    EXPECT_TRUE(ran);
}

// AS-EX-014
TEST_F(ProcessEventsTest, Given_TaskRunByProcessEvents_When_CheckingIsThisThread_Then_ItIsTrueUntilProcessEventsReturns)
{
    auto& executor = *as::Executor::thisThread();
    bool insideTask = false;
    executor.post([&] { insideTask = executor.isThisThread(); });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(insideTask);
    EXPECT_FALSE(executor.isThisThread());
}

// AS-TS-009, AS-FP-023
template<typename T>
concept HasBlockingWait =
    requires(T& value) { value.waitFor(1ms); } || requires(T& value) { value.wait(); } || requires(T& value) { value.get(); };

TEST_F(ProcessEventsTest, Given_TestingLibrary_When_Inspected_Then_ItHasNoRealTimeBlockingHelper)
{
    static_assert(!HasBlockingWait<as::testing::TestExecutor>);
    static_assert(!HasBlockingWait<as::testing::TestExecutorFactory>);
    SUCCEED();
}

// AS-TS-002, AS-RT-009
TEST_F(ProcessEventsTest, Given_TestThread_When_ThisThreadIsCalledRepeatedly_Then_ItIsTheSameSingleExecutor)
{
    EXPECT_EQ(as::Executor::thisThread(), as::Executor::thisThread());
    EXPECT_EQ(as::Executor::thisThread().get(), &as::testing::testExecutor());
}

// AS-RT-009
TEST_F(ProcessEventsDeathTest, Given_TestRuntime_When_AnotherThreadCreatesAnExecutor_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            std::promise<void> returned;
            std::thread worker{[&returned] {
                std::ignore = as::Executor::thisThread();
                returned.set_value();
            }};
            worker.detach();
            returned.get_future().wait();
        },
        ::testing::KilledBySignal(SIGABRT), "exactly one executor, on the test thread");
}

// AS-RT-009
TEST_F(ProcessEventsDeathTest, Given_NoTestRuntime_When_ProcessEventsIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            as::Runtime::terminate();
            as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
            std::ignore = as::testing::processEvents();
        },
        ::testing::KilledBySignal(SIGABRT), "not a TestExecutor");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
