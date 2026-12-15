// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/detail/thread_name.h"
#include "as/event_loop.h"
#include "as/executor.h"
#include "as/executor_factory.h"
#include "as/log/log.h"
#include "as/runtime.h"
#include "as/thread.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

/// Creates EventLoops and remembers the thread and executor of each call.
class RecordingFactory final : public as::ExecutorFactory
{
public:
    [[nodiscard]] std::shared_ptr<as::Executor> makeExecutor() override
    {
        auto executor = std::make_shared<as::EventLoop>();
        const std::scoped_lock lock{m_mutex};
        m_calls.push_back({.thread = std::this_thread::get_id(), .executor = executor});
        return executor;
    }

    struct Call
    {
        std::thread::id thread;
        std::shared_ptr<as::Executor> executor;
    };

    [[nodiscard]] std::vector<Call> calls() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_calls;
    }

private:
    mutable std::mutex m_mutex;
    std::vector<Call> m_calls;
};

class ThreadTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        as::testing_support::installStderrTestSink();
        as::Runtime::terminate();
    }

    void TearDown() override
    {
        as::Runtime::terminate();
        as::log::setSink(nullptr);
    }

    /// Posts @p task to @p thread, and runs the test thread's executor until the task, run on the worker, has finished.
    template<typename Task>
    static void runOn(as::Thread& thread, Task task)
    {
        const std::shared_ptr<as::Executor>& testExecutor = as::Executor::thisThread();
        thread.post([testExecutor, task = std::move(task)]() mutable {
            task();
            testExecutor->post([testExecutor] { testExecutor->stop(); });
        });
        EXPECT_EQ(testExecutor->run(), 0);
    }
};

// AS-TH-001
TEST_F(ThreadTest, Given_NewThread_When_ConstructorReturns_Then_ExecutorIsNonNull)
{
    as::Thread thread;

    EXPECT_NE(thread.executor(), nullptr);

    thread.syncJoin();
}

// AS-TH-001
TEST_F(ThreadTest, Given_RuntimeFactory_When_ThreadIsConstructed_Then_TheWorkerCreatedItsExecutorThroughTheFactory)
{
    auto factory = std::make_unique<RecordingFactory>();
    const RecordingFactory& recorded = *factory;
    as::Runtime::initialize(std::move(factory));

    as::Thread thread;

    // initialize() made this thread the main thread (AS-RT-014), which is the first call; the worker made the second.
    const auto calls = recorded.calls();
    ASSERT_EQ(calls.size(), 2U);
    EXPECT_EQ(calls.front().thread, std::this_thread::get_id());
    EXPECT_EQ(calls.back().executor, thread.executor());
    EXPECT_NE(calls.back().thread, std::this_thread::get_id());
    thread.syncJoin();
}

// AS-TH-003
TEST_F(ThreadTest, Given_Thread_When_ATaskAsksForThisThread_Then_ItIsTheThreadsExecutor)
{
    as::Thread thread;
    std::shared_ptr<as::Executor> seen;
    bool isThisThread = false;

    runOn(thread, [&seen, &isThisThread] {
        seen = as::Executor::thisThread();
        isThisThread = seen->isThisThread();
    });

    EXPECT_EQ(seen, thread.executor());
    EXPECT_TRUE(isThisThread);
    thread.syncJoin();
}

// AS-TH-002
TEST_F(ThreadTest, Given_ImmediateTasks_When_Posted_Then_TheyRunOnTheWorkerInPostOrder)
{
    as::Thread thread;
    std::vector<int> order;
    std::vector<std::thread::id> ranOn;
    for (int i = 0; i < 3; ++i) {
        thread.post([&order, &ranOn, i] {
            order.push_back(i);
            ranOn.push_back(std::this_thread::get_id());
        });
    }

    runOn(thread, [] {});

    EXPECT_EQ(order, (std::vector<int>{0, 1, 2}));
    ASSERT_EQ(ranOn.size(), 3U);
    EXPECT_NE(ranOn.front(), std::this_thread::get_id());
    EXPECT_EQ(ranOn.front(), ranOn.back());
    thread.syncJoin();
}

// AS-TH-002
TEST_F(ThreadTest, Given_TasksPostedFromSeveralThreads_When_TheyRun_Then_EachPostersTasksKeepTheirOrder)
{
    constexpr int posterCount = 4;
    constexpr int tasksPerPoster = 100;
    as::Thread thread;
    std::vector<std::vector<int>> seen(posterCount);
    {
        std::vector<std::jthread> posters;
        posters.reserve(posterCount);
        for (int poster = 0; poster < posterCount; ++poster) {
            posters.emplace_back([&thread, &seen, poster] {
                for (int i = 0; i < tasksPerPoster; ++i) {
                    thread.post([&seen, poster, i] { seen.at(static_cast<std::size_t>(poster)).push_back(i); });
                }
            });
        }
    }

    runOn(thread, [] {});

    for (const auto& tasks : seen) {
        ASSERT_EQ(tasks.size(), static_cast<std::size_t>(tasksPerPoster));
        EXPECT_TRUE(std::ranges::is_sorted(tasks));
    }
    thread.syncJoin();
}

// AS-TH-002, AS-EX-004
TEST_F(ThreadTest, Given_DelayedTasks_When_Posted_Then_TheyRunNoEarlierThanNowPlusDelayAndInPostOrder)
{
    constexpr as::Executor::Delay delay{20};
    as::Thread thread;
    const std::shared_ptr<as::Executor>& testExecutor = as::Executor::thisThread();
    const auto postedAt = thread.executor()->now();
    std::vector<int> order;
    std::chrono::milliseconds ranAt{};
    thread.post(delay, [&order] { order.push_back(1); });
    thread.post(delay, [&order] { order.push_back(2); });
    thread.post(delay, [&, testExecutor] {
        order.push_back(3);
        ranAt = thread.executor()->now();
        testExecutor->post([testExecutor] { testExecutor->stop(); });
    });

    EXPECT_EQ(testExecutor->run(), 0);

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
    EXPECT_GE(ranAt, postedAt + delay);
    thread.syncJoin();
}

// AS-TH-004
TEST_F(ThreadTest, Given_NoName_When_Constructed_Then_NameIsEmpty)
{
    as::Thread thread;

    EXPECT_EQ(thread.name(), "");

    thread.syncJoin();
}

// AS-TH-004
TEST_F(ThreadTest, Given_ShortName_When_Constructed_Then_NameAndOsThreadNameAreThatName)
{
    as::Thread thread{"worker"};
    std::string osName;

    runOn(thread, [&osName] { osName = as::detail::thisThreadName(); });

    EXPECT_EQ(thread.name(), "worker");
    EXPECT_EQ(osName, "worker");
    thread.syncJoin();
}

// AS-TH-004
TEST_F(ThreadTest, Given_NameLongerThan15Characters_When_Constructed_Then_NameAndOsThreadNameAreCutTo15)
{
    as::Thread thread{"a-very-long-thread-name"};
    std::string osName;

    runOn(thread, [&osName] { osName = as::detail::thisThreadName(); });

    EXPECT_EQ(thread.name(), "a-very-long-thr");
    EXPECT_EQ(osName, "a-very-long-thr");
    thread.syncJoin();
}

// AS-TH-004
TEST_F(ThreadTest, Given_NameOfExactly15Characters_When_Constructed_Then_ItIsKept)
{
    as::Thread thread{std::optional<std::string_view>{"exactly-15-char"}};

    EXPECT_EQ(thread.name(), "exactly-15-char");

    thread.syncJoin();
}

/// Sets a flag when destroyed, so that tests can see when a task's captures are released.
class DestructionFlag
{
public:
    explicit DestructionFlag(std::shared_ptr<std::atomic<bool>> destroyed)
        : m_destroyed{std::move(destroyed)}
    {}
    DestructionFlag(const DestructionFlag&) = delete;
    DestructionFlag& operator=(const DestructionFlag&) = delete;
    DestructionFlag(DestructionFlag&&) = default;
    DestructionFlag& operator=(DestructionFlag&&) = default;
    ~DestructionFlag()
    {
        if (m_destroyed) {
            m_destroyed->store(true);
        }
    }

private:
    std::shared_ptr<std::atomic<bool>> m_destroyed;
};

// AS-TH-005
TEST_F(ThreadTest, Given_QueuedAndDelayedTasks_When_Joined_Then_ImmediateOnesRunDelayedOnesAreDroppedAndOnJoinedRunsOnTheCreator)
{
    as::Thread thread;
    const std::shared_ptr<as::Executor>& testExecutor = as::Executor::thisThread();
    const auto delayedDestroyed = std::make_shared<std::atomic<bool>>(false);
    std::vector<int> order;
    bool delayedRan = false;
    std::thread::id joinedOn;
    thread.post([&order] { order.push_back(1); });
    thread.post(std::chrono::hours{1}, [&delayedRan, flag = DestructionFlag{delayedDestroyed}] { delayedRan = true; });
    thread.post([&order] { order.push_back(2); });

    thread.join([&order, &joinedOn, testExecutor] {
        order.push_back(3);
        joinedOn = std::this_thread::get_id();
        testExecutor->stop();
    });
    EXPECT_EQ(testExecutor->run(), 0);

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
    EXPECT_EQ(joinedOn, std::this_thread::get_id());
    EXPECT_FALSE(delayedRan);
    EXPECT_TRUE(delayedDestroyed->load());
}

// AS-TH-005
TEST_F(ThreadTest, Given_TaskThatStopsTheThreadsExecutor_When_JoinedLater_Then_TheThreadStillRunsTasksAndOnJoinedRuns)
{
    as::Thread thread;
    const std::shared_ptr<as::Executor>& testExecutor = as::Executor::thisThread();
    bool laterRan = false;
    thread.post([&thread] { thread.executor()->stop(); });
    thread.post([&laterRan] { laterRan = true; });

    thread.join([testExecutor] { testExecutor->stop(5); });

    EXPECT_EQ(testExecutor->run(), 5);
    EXPECT_TRUE(laterRan);
}

// AS-TH-006
TEST_F(ThreadTest, Given_QueuedAndDelayedTasks_When_SyncJoined_Then_ImmediateOnesRanAndDelayedOnesAreReleasedOnReturn)
{
    as::Thread thread;
    const auto delayedDestroyed = std::make_shared<std::atomic<bool>>(false);
    std::vector<int> order;
    thread.post([&order] { order.push_back(1); });
    thread.post(std::chrono::hours{1}, [flag = DestructionFlag{delayedDestroyed}] {});
    thread.post([&order] { order.push_back(2); });

    thread.syncJoin();

    EXPECT_EQ(order, (std::vector<int>{1, 2}));
    EXPECT_TRUE(delayedDestroyed->load());
    EXPECT_FALSE(thread.executor()->isThisThread());
}

// AS-TH-012
TEST_F(ThreadTest, Given_RetainedExecutorOfAJoinedThread_When_PostedTo_Then_ItIsAcceptedAndTheTaskDiesWithTheExecutor)
{
    std::shared_ptr<as::Executor> retained;
    const auto taskDestroyed = std::make_shared<std::atomic<bool>>(false);
    {
        as::Thread thread;
        retained = thread.executor();
        thread.syncJoin();

        retained->post([flag = DestructionFlag{taskDestroyed}] {});
        retained->post(std::chrono::milliseconds{1}, [] {});
    }
    EXPECT_FALSE(taskDestroyed->load());

    retained.reset();

    EXPECT_TRUE(taskDestroyed->load());
}

using ThreadDeathTest = ThreadTest;

// AS-TH-007
TEST_F(ThreadDeathTest, Given_Thread_When_JoinIsCalledFromAnotherThread_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread;
            std::thread{[&thread] { thread.join([] {}); }}.join();
        },
        "Thread::join\\(\\) called from a thread other than the one that created the Thread");
}

// AS-TH-007
TEST_F(ThreadDeathTest, Given_Thread_When_SyncJoinIsCalledFromAnotherThread_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread;
            std::thread{[&thread] { thread.syncJoin(); }}.join();
        },
        "Thread::syncJoin\\(\\) called from a thread other than the one that created the Thread");
}

// AS-TH-007
TEST_F(ThreadDeathTest, Given_JoinedThread_When_DestroyedOnAnotherThread_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            auto thread = std::make_unique<as::Thread>();
            thread->syncJoin();
            std::thread{[&thread] { thread.reset(); }}.join();
        },
        "Thread destroyed on a thread other than the one that created it");
}

// AS-TH-008
TEST_F(ThreadDeathTest, Given_ThreadThatWasNotJoined_When_Destroyed_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH({ const as::Thread thread; }, "Thread destroyed without join\\(\\) or syncJoin\\(\\)");
}

// AS-TH-009
TEST_F(ThreadDeathTest, Given_JoinedThread_When_PostIsCalled_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread;
            thread.syncJoin();
            thread.post([] {});
        },
        "Thread::post\\(\\) called after join\\(\\) or syncJoin\\(\\)");
}

// AS-TH-009
TEST_F(ThreadDeathTest, Given_JoinedThread_When_DelayedPostIsCalled_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread;
            thread.join([] {});
            thread.post(std::chrono::milliseconds{1}, [] {});
        },
        "Thread::post\\(\\) called after join\\(\\) or syncJoin\\(\\)");
}

// AS-TH-009
TEST_F(ThreadDeathTest, Given_JoinedThread_When_JoinIsCalledAgain_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread;
            thread.join([] {});
            thread.join([] {});
        },
        "join\\(\\) or syncJoin\\(\\) called twice");
}

// AS-TH-009
TEST_F(ThreadDeathTest, Given_SyncJoinedThread_When_SyncJoinIsCalledAgain_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread;
            thread.syncJoin();
            thread.syncJoin();
        },
        "join\\(\\) or syncJoin\\(\\) called twice");
}

// AS-TH-010
TEST_F(ThreadDeathTest, Given_TaskThatThrows_When_ItRunsOnTheThread_Then_TheExceptionIsLoggedAndTheProcessTerminates)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread{"thrower"};
            thread.post([] { throw std::runtime_error{"worker failed"}; });
            thread.syncJoin();
        },
        "worker failed.*An exception escaped the executor of Thread 'thrower'");
}

// AS-RT-011
TEST_F(ThreadDeathTest, Given_LiveThread_When_RuntimeTerminateIsCalled_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            const as::Thread thread;
            as::Runtime::terminate();
        },
        "Runtime::terminate\\(\\) called while a Thread exists");
}

// AS-RT-011
TEST_F(ThreadTest, Given_AllThreadsDestroyed_When_RuntimeTerminateIsCalled_Then_ItEndsTheGeneration)
{
    {
        as::Thread thread;
        thread.syncJoin();
    }

    as::Runtime::terminate();
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
