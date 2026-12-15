// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/composition.h"
#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/runtime.h"
#include "as/thread.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

// AS-CM-015: result types are the ones of execute(context, ...).
constexpr auto addOne = [](int value) { return value + 1; };
static_assert(std::is_same_v<decltype(as::execute(std::declval<as::Thread&>(), addOne, 1)), as::Future<int>>);
static_assert(std::is_same_v<decltype(as::execute(std::declval<as::Thread&>(), [] {})), as::Future<void>>);

// The test runtime allows one executor only (AS-RT-009), so these tests use the default runtime and a real Thread. They
// synchronise through syncJoin(), which runs the queued tasks first, and then poll the test thread's executor.
class ExecuteThreadTest : public ::testing::Test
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
};

using ExecuteThreadDeathTest = ExecuteThreadTest;

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CM-015
TEST_F(ExecuteThreadTest, Given_Function_When_ExecuteOnThread_Then_ItRunsOnTheWorkerAndTheContinuationOnTheCallersContext)
{
    const std::thread::id caller = std::this_thread::get_id();
    std::optional<std::thread::id> worker;
    std::optional<std::thread::id> continuation;
    std::optional<int> received;
    {
        as::Thread thread{"worker"};
        const as::Context context;

        std::ignore = as::execute(
                          thread,
                          [&worker](int left, int right) {
                              worker = std::this_thread::get_id();
                              return left + right;
                          },
                          20, 22)
                          .then(context, [&](int result) {
                              continuation = std::this_thread::get_id();
                              received = result;
                          });
        thread.syncJoin();
        EXPECT_FALSE(received.has_value());
        EXPECT_TRUE(as::Executor::thisThread()->poll());
    }

    EXPECT_EQ(received, std::optional<int>{42});
    EXPECT_NE(worker, std::optional<std::thread::id>{caller});
    EXPECT_TRUE(worker.has_value());
    EXPECT_EQ(continuation, std::optional<std::thread::id>{caller});
}

// AS-CM-015
TEST_F(ExecuteThreadTest, Given_VoidFunction_When_ExecuteOnThread_Then_FutureVoidBecomesReady)
{
    bool ran = false;
    bool ready = false;
    {
        as::Thread thread;
        const as::Context context;

        std::ignore = as::execute(thread, [&ran] { ran = true; }).then(context, [&ready] { ready = true; });
        thread.syncJoin();
        EXPECT_TRUE(as::Executor::thisThread()->poll());
    }

    EXPECT_TRUE(ran);
    EXPECT_TRUE(ready);
}

// AS-CM-015
TEST_F(ExecuteThreadTest, Given_Arguments_When_ExecuteOnThread_Then_TheyAreCopiedIntoTheTask)
{
    std::optional<std::string> seen;
    {
        as::Thread thread;
        std::string text = "original";

        std::ignore = as::execute(thread, [&seen](std::string value) { seen = std::move(value); }, text);
        text = "changed";
        thread.syncJoin();
    }

    EXPECT_EQ(seen, std::optional<std::string>{"original"});
}

// AS-CM-015, AS-TH-010
TEST_F(ExecuteThreadDeathTest, Given_ThrowingFunction_When_ExecuteOnThread_Then_TheProcessTerminates)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::Thread thread{"thrower"};
            std::ignore = as::execute(thread, []() -> int { throw std::runtime_error{"worker failed"}; });
            thread.syncJoin();
        },
        "worker failed.*An exception escaped the executor of Thread 'thrower'");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
