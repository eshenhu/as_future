// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/adapters/asio_executor.h"
#include "executor_conformance.h"
#include "slow_task_warnings.h"
#include "timer_suite.h"

#include <gtest/gtest.h>

#include <exception>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>

#include <asio/post.hpp>

namespace {

struct AsioExecutorTypes
{
    using ExecutorType = as::AsioExecutor;
    using FactoryType = as::AsioExecutorFactory;
};

} // namespace

AS_INSTANTIATE_EXECUTOR_CONFORMANCE(AsioExecutor, as::AsioExecutor);
AS_INSTANTIATE_SLOW_TASK_WARNINGS(AsioExecutor, AsioExecutorTypes);
AS_INSTANTIATE_TIMER_SUITE(AsioExecutor, AsioExecutorTypes);

namespace {

// TEST declares a class named after the Given_When_Then test name, and EXPECT_THROW expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-EX-001: asio handlers posted through ioContext() run on the loop thread, like tasks.
TEST(AsioExecutorTest, Given_HandlerPostedToTheIoContext_When_Run_Then_ItRunsOnTheLoopThread)
{
    as::AsioExecutor executor;
    bool onLoopThread = false;
    asio::post(executor.ioContext(), [&executor, &onLoopThread] {
        onLoopThread = executor.isThisThread();
        executor.stop(8);
    });

    EXPECT_EQ(executor.run(), 8);

    EXPECT_TRUE(onLoopThread);
}

// AS-EX-001, AS-EX-010
TEST(AsioExecutorTest, Given_WaitingRun_When_AnotherThreadPostsAHandlerToTheIoContext_Then_RunWakesUpAndRunsIt)
{
    as::AsioExecutor executor;
    std::promise<void> started;
    const std::jthread poster([&executor, running = started.get_future()] {
        running.wait();
        asio::post(executor.ioContext(), [&executor] { executor.stop(3); });
    });
    executor.post([&started] { started.set_value(); });

    EXPECT_EQ(executor.run(), 3);
}

// AS-EX-009
TEST(AsioExecutorTest, Given_ReadyHandler_When_Polled_Then_ItRunsOnThePollingThreadAndPollReturnsTrue)
{
    as::AsioExecutor executor;
    bool onPollingThread = false;
    asio::post(executor.ioContext(), [&executor, &onPollingThread] { onPollingThread = executor.isThisThread(); });

    EXPECT_TRUE(executor.poll());

    EXPECT_TRUE(onPollingThread);
}

// AS-EX-009: the internal wake-up of a post() is not a handler of the caller, so it does not count as work done.
TEST(AsioExecutorTest, Given_OnlyADelayedTaskNotYetDue_When_PolledTwice_Then_NeitherPollReportsWork)
{
    as::AsioExecutor executor;
    executor.post(std::chrono::hours{1}, [] {});

    EXPECT_FALSE(executor.poll());
    EXPECT_FALSE(executor.poll());
}

// AS-EX-015, AS-EX-016: a throwing asio handler goes through the exception handler, like a throwing task.
TEST(AsioExecutorTest, Given_HandlerThatThrows_When_Run_Then_TheExceptionHandlerGetsItAndTheLoopContinues)
{
    as::AsioExecutor executor;
    std::string handled;
    executor.setExceptionHandler([&handled](const std::exception_ptr& error) {
        try {
            std::rethrow_exception(error);
        } catch (const std::runtime_error& e) {
            handled = e.what();
        }
    });
    asio::post(executor.ioContext(), [] { throw std::runtime_error{"handler failed"}; });
    asio::post(executor.ioContext(), [&executor] { executor.stop(4); });

    EXPECT_EQ(executor.run(), 4);

    EXPECT_EQ(handled, "handler failed");
}

// AS-EX-013: with the default handler, a throwing asio handler makes poll() re-throw.
TEST(AsioExecutorTest, Given_DefaultHandler_When_AHandlerThrowsDuringPoll_Then_PollRethrowsIt)
{
    as::AsioExecutor executor;
    asio::post(executor.ioContext(), [] { throw std::runtime_error{"handler failed"}; });

    EXPECT_THROW(std::ignore = executor.poll(), std::runtime_error);
    EXPECT_FALSE(executor.isThisThread());
}

// AS-RT-008: the asio factory creates a new AsioExecutor for each thread.
TEST(AsioExecutorTest, Given_Factory_When_MakeExecutorIsCalled_Then_ItReturnsANewAsioExecutorEachTime)
{
    as::AsioExecutorFactory factory;

    const auto first = factory.makeExecutor();
    const auto second = factory.makeExecutor();

    ASSERT_NE(dynamic_cast<as::AsioExecutor*>(first.get()), nullptr);
    ASSERT_NE(dynamic_cast<as::AsioExecutor*>(second.get()), nullptr);
    EXPECT_NE(first, second);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
