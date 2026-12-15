// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/adapters/asio_executor.h"
#include "as/event_loop.h"
#include "as/executor.h"
#include "as/executor_factory.h"
#include "as/log/log.h"
#include "as/runtime.h"
#include "as/testing/test_executor.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace {

// NOLINTBEGIN(readability-identifier-naming)

/// True if @p executor is of the type that the factory selected by //executor:default_factory creates.
[[nodiscard]] bool isDefaultExecutorType(const as::Executor& executor)
{
#ifdef AS_EXPECT_EVENT_LOOP_DEFAULT
    return dynamic_cast<const as::EventLoop*>(&executor) != nullptr;
#else
    return dynamic_cast<const as::AsioExecutor*>(&executor) != nullptr;
#endif
}

class NullExecutorFactory final : public as::ExecutorFactory
{
public:
    [[nodiscard]] std::shared_ptr<as::Executor> makeExecutor() override
    {
        return nullptr;
    }
};

class RuntimeTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::testing_support::installStderrTestSink();
        as::Runtime::terminate();
    }

    void TearDown() override
    {
        as::Runtime::terminate();
        as::log::setSink(nullptr);
    }
};

using RuntimeDeathTest = RuntimeTest;

// AS-RT-001
TEST_F(RuntimeTest, Given_Generation_When_ThisThreadIsCalledTwiceOnOneThread_Then_ItReturnsTheSameExecutor)
{
    const std::shared_ptr<as::Executor>& first = as::Executor::thisThread();
    const std::shared_ptr<as::Executor>& second = as::Executor::thisThread();

    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first, second);
}

// AS-RT-002
TEST_F(RuntimeTest, Given_Generation_When_ThisThreadIsCalledOnDifferentThreads_Then_EachGetsItsOwnExecutor)
{
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy must outlive terminate(), which replaces the cached reference.
    const std::shared_ptr<as::Executor> mainExecutor = as::Executor::thisThread();
    std::shared_ptr<as::Executor> otherExecutor;
    std::thread{[&otherExecutor] { otherExecutor = as::Executor::thisThread(); }}.join();

    ASSERT_NE(mainExecutor, nullptr);
    ASSERT_NE(otherExecutor, nullptr);
    EXPECT_NE(mainExecutor, otherExecutor);
}

// AS-RT-003
TEST_F(RuntimeTest, Given_TerminateThenInitialize_When_ThisThreadIsCalled_Then_ItReturnsANewExecutor)
{
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy must outlive terminate(), which replaces the cached reference.
    const std::shared_ptr<as::Executor> firstGeneration = as::Executor::thisThread();

    as::Runtime::terminate();
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
    const std::shared_ptr<as::Executor>& secondGeneration = as::Executor::thisThread();

    ASSERT_NE(firstGeneration, nullptr);
    ASSERT_NE(secondGeneration, nullptr);
    EXPECT_NE(firstGeneration, secondGeneration);
    EXPECT_EQ(secondGeneration, as::Executor::thisThread());
}

// AS-RT-003: generation-mismatch — an executor from an ended generation is never handed out again.
TEST_F(RuntimeTest, Given_ExecutorFromEndedGeneration_When_ThisThreadIsCalledAgain_Then_ThatExecutorIsNotReturned)
{
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy must outlive terminate(), which replaces the cached reference.
    const std::shared_ptr<as::Executor> ended = as::Executor::thisThread();
    as::Runtime::terminate();
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());

    EXPECT_NE(ended, as::Executor::thisThread());
}

// AS-RT-004
TEST_F(RuntimeTest, Given_NoInitialize_When_ThisThreadIsCalled_Then_DefaultFactoryCreatesAnExecutor)
{
    const std::shared_ptr<as::Executor>& executor = as::Executor::thisThread();

    ASSERT_NE(executor, nullptr);
    EXPECT_TRUE(isDefaultExecutorType(*executor));
}

// AS-RT-008: without a flag override the default executor is the asio one; --//executor:default_factory=//executor:event_loop
// selects EventLoop. The core target's dependencies are checked by //test/build:core_has_no_asio_test.
TEST_F(RuntimeTest, Given_DefaultFactoryFlag_When_ThisThreadIsCalled_Then_TheSelectedExecutorTypeIsCreated)
{
    const std::shared_ptr<as::Executor>& executor = as::Executor::thisThread();

    ASSERT_NE(executor, nullptr);
#ifdef AS_EXPECT_EVENT_LOOP_DEFAULT
    EXPECT_NE(dynamic_cast<as::EventLoop*>(executor.get()), nullptr);
    EXPECT_EQ(dynamic_cast<as::AsioExecutor*>(executor.get()), nullptr);
#else
    EXPECT_NE(dynamic_cast<as::AsioExecutor*>(executor.get()), nullptr);
    EXPECT_EQ(dynamic_cast<as::EventLoop*>(executor.get()), nullptr);
#endif
}

// AS-RT-013
TEST_F(RuntimeTest, Given_Terminate_When_ThisThreadIsCalledWithoutInitialize_Then_DefaultFactoryStartsANewGeneration)
{
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy must outlive terminate(), which replaces the cached reference.
    const std::shared_ptr<as::Executor> before = as::Executor::thisThread();
    as::Runtime::terminate();

    const std::shared_ptr<as::Executor>& after = as::Executor::thisThread();

    ASSERT_NE(after, nullptr);
    EXPECT_NE(before, after);
    EXPECT_TRUE(isDefaultExecutorType(*after));
}

// AS-RT-005
TEST_F(RuntimeTest, Given_NoGeneration_When_TerminateIsCalled_Then_ItIsANoOp)
{
    as::Runtime::terminate();
    as::Runtime::terminate();
}

// AS-RT-005
TEST_F(RuntimeDeathTest, Given_ActiveGeneration_When_InitializeIsCalledAgain_Then_ItAborts)
{
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());

    EXPECT_DEATH(as::Runtime::initialize(std::make_unique<as::EventLoopFactory>()),
                 "Runtime::initialize\\(\\) called while a generation is active");
}

// AS-RT-012
TEST_F(RuntimeDeathTest, Given_ImplicitGeneration_When_InitializeIsCalled_Then_ItAbortsNamingTheCause)
{
    std::ignore = as::Executor::thisThread();

    EXPECT_DEATH(as::Runtime::initialize(std::make_unique<as::EventLoopFactory>()), "implicitly with the default factory");
}

// AS-RT-005 / null factory
TEST_F(RuntimeDeathTest, Given_NullFactory_When_InitializeIsCalled_Then_ItAborts)
{
    EXPECT_DEATH(as::Runtime::initialize(nullptr), "null factory");
}

// AS-RT-006
TEST_F(RuntimeDeathTest, Given_FactoryReturningNull_When_ThisThreadIsCalled_Then_ItAborts)
{
    // initialize() binds the main thread (AS-RT-014), which creates this thread's executor.
    EXPECT_DEATH(as::Runtime::initialize(std::make_unique<NullExecutorFactory>()), "null executor");
}

// AS-RT-014: initialize() makes the calling thread the main thread, seen from every thread.
TEST_F(RuntimeTest, Given_InitializeOnThreadA_When_MainThreadIsCalledOnAAndOnAnotherThread_Then_BothGetTheExecutorOfA)
{
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
    std::shared_ptr<as::Executor> fromOther;
    std::thread{[&fromOther] { fromOther = as::Executor::mainThread(); }}.join();

    EXPECT_EQ(as::Executor::mainThread(), as::Executor::thisThread());
    EXPECT_EQ(fromOther, as::Executor::thisThread());
}

// AS-RT-007: the first caller in an implicitly started generation becomes the main thread, even a worker.
TEST_F(RuntimeTest, Given_ImplicitGeneration_When_AWorkerCallsMainThreadFirst_Then_TheWorkerIsTheMainThread)
{
    std::shared_ptr<as::Executor> workerMain;
    std::shared_ptr<as::Executor> workerOwn;
    std::thread{[&] {
        workerMain = as::Executor::mainThread();
        workerOwn = as::Executor::thisThread();
    }}.join();

    ASSERT_NE(workerMain, nullptr);
    EXPECT_EQ(workerMain, workerOwn);
    EXPECT_EQ(as::Executor::mainThread(), workerMain);
    EXPECT_NE(as::Executor::thisThread(), workerMain);
}

// AS-RT-007: without a generation it starts one with the default factory and never aborts.
TEST_F(RuntimeTest, Given_NoGeneration_When_MainThreadIsCalled_Then_DefaultFactoryStartsOneAndBindsTheCaller)
{
    const std::shared_ptr<as::Executor>& main = as::Executor::mainThread();

    ASSERT_NE(main, nullptr);
    EXPECT_TRUE(isDefaultExecutorType(*main));
    EXPECT_EQ(main, as::Executor::thisThread());
}

// AS-RT-007, AS-RT-014: terminate() ends the binding; an executor of an earlier generation is never returned.
TEST_F(RuntimeTest, Given_Terminate_When_MainThreadIsCalledAgain_Then_ANewExecutorIsReturned)
{
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy must outlive terminate(), which replaces the cached reference.
    const std::shared_ptr<as::Executor> ended = as::Executor::mainThread();
    as::Runtime::terminate();

    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy must outlive terminate(), which replaces the cached reference.
    const std::shared_ptr<as::Executor> next = as::Executor::mainThread();
    ASSERT_NE(next, nullptr);
    EXPECT_NE(next, ended);

    as::Runtime::terminate();
    std::shared_ptr<as::Executor> fromOther;
    std::thread{[&fromOther] { fromOther = as::Executor::mainThread(); }}.join();
    EXPECT_NE(fromOther, ended);
    EXPECT_NE(fromOther, next);
}

// AS-RT-015: under the test runtime the main thread is the test thread, and no executor is created elsewhere.
TEST_F(RuntimeTest, Given_TestRuntime_When_MainThreadIsCalledOnAnotherThread_Then_ItIsTheTestExecutor)
{
    as::Runtime::initialize(std::make_unique<as::testing::TestExecutorFactory>());
    std::shared_ptr<as::Executor> fromOther;
    std::thread{[&fromOther] { fromOther = as::Executor::mainThread(); }}.join();

    ASSERT_NE(fromOther, nullptr);
    EXPECT_EQ(fromOther, as::Executor::thisThread());
    EXPECT_NE(dynamic_cast<as::testing::TestExecutor*>(fromOther.get()), nullptr);
}

// AS-RT-007: concurrent first callers agree on one main executor.
TEST_F(RuntimeTest, Given_ImplicitGeneration_When_ManyThreadsCallMainThread_Then_TheyAllGetTheSameExecutor)
{
    constexpr int threadCount = 8;
    std::vector<std::shared_ptr<as::Executor>> results(threadCount);
    {
        std::vector<std::thread> threads;
        threads.reserve(static_cast<std::size_t>(threadCount));
        for (int i = 0; i < threadCount; ++i) {
            threads.emplace_back([&results, i] { results.at(static_cast<std::size_t>(i)) = as::Executor::mainThread(); });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
    }

    for (const auto& result : results) {
        ASSERT_NE(result, nullptr);
        EXPECT_EQ(result, results.front());
    }
}

// NOLINTEND(readability-identifier-naming)

} // namespace
