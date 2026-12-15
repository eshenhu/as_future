// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/testing/fixture.h"
#include "as/testing/test_promise.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <memory>
#include <tuple>
#include <type_traits>

namespace {

class TestPromiseTest : public as::testing::Test
{};

class TestPromiseDeathTest : public as::testing::Test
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

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-TS-006
TEST_F(TestPromiseTest, Given_NewPromise_When_Inspected_Then_NeitherRequestedNorCompleted)
{
    const as::testing::TestPromise<int> promise;

    EXPECT_FALSE(promise.isRequested());
    EXPECT_FALSE(promise.isCompleted());
}

// AS-TS-006
TEST_F(TestPromiseTest, Given_Promise_When_FutureThenFulfill_Then_FlagsFollowTheCalls)
{
    const as::testing::TestPromise<int> promise;

    const auto future = promise.future();
    EXPECT_TRUE(promise.isRequested());
    EXPECT_FALSE(promise.isCompleted());

    promise.fulfill(7);
    EXPECT_TRUE(promise.isCompleted());
}

// AS-TS-006
TEST_F(TestPromiseTest, Given_FulfilledBeforeFuture_When_Inspected_Then_NotCompletedUntilFutureIsRequested)
{
    const as::testing::TestPromise<int> promise;

    promise.fulfill(7);
    EXPECT_FALSE(promise.isCompleted());

    const auto future = promise.future();
    EXPECT_TRUE(promise.isCompleted());
}

// AS-TS-006 / the continuation runs after fulfil and processEvents
TEST_F(TestPromiseTest, Given_AttachedContinuation_When_Fulfilled_Then_ItRunsOnlyAfterProcessEvents)
{
    const as::Context context;
    const as::testing::TestPromise<int> promise;
    int seen = 0;
    std::ignore = promise.future().then(context, [&seen](int value) { seen = value; });

    std::ignore = as::testing::processEvents();
    EXPECT_EQ(seen, 0);

    promise.fulfill(42);
    EXPECT_EQ(seen, 0);

    std::ignore = as::testing::processEvents();
    EXPECT_EQ(seen, 42);
}

// AS-TS-006 / void
TEST_F(TestPromiseTest, Given_VoidPromise_When_FulfilledWithoutArgument_Then_ContinuationRuns)
{
    const as::Context context;
    const as::testing::TestPromise<void> promise;
    bool ran = false;
    std::ignore = promise.future().then(context, [&ran] { ran = true; });

    promise.fulfill();
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(promise.isCompleted());
}

// AS-TS-006 / move-only T
TEST_F(TestPromiseTest, Given_MoveOnlyResult_When_Fulfilled_Then_ContinuationReceivesIt)
{
    const as::Context context;
    const as::testing::TestPromise<std::unique_ptr<int>> promise;
    int seen = 0;
    std::ignore = promise.future().then(context, [&seen](std::unique_ptr<int> value) { seen = *value; });

    promise.fulfill(std::make_unique<int>(5));
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, 5);
}

// AS-TS-006 / callable
TEST_F(TestPromiseTest, Given_Promise_When_CalledAsCallback_Then_ItFulfills)
{
    const as::Context context;
    const as::testing::TestPromise<int> promise;
    int seen = 0;
    std::ignore = promise.future().then(context, [&seen](int value) { seen = value; });

    promise(9);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, 9);
}

// AS-TS-006 / callable void
TEST_F(TestPromiseTest, Given_VoidPromise_When_CalledAsCallback_Then_ItFulfills)
{
    const as::testing::TestPromise<void> promise;
    const auto future = promise.future();

    promise();

    EXPECT_TRUE(promise.isCompleted());
}

// AS-TS-006 / copies share one promise
TEST_F(TestPromiseTest, Given_Copy_When_UsedThroughEither_Then_TheFlagsAreShared)
{
    const as::testing::TestPromise<int> original;
    const auto copy = original; // NOLINT(performance-unnecessary-copy-initialization)

    const auto future = copy.future();
    EXPECT_TRUE(original.isRequested());

    original.fulfill(1);
    EXPECT_TRUE(copy.isCompleted());
}

// AS-TS-006 / [[nodiscard]]
TEST_F(TestPromiseTest, Given_TestPromise_When_Inspected_Then_FutureTypeMatches)
{
    static_assert(std::is_same_v<decltype(std::declval<as::testing::TestPromise<int>&>().future()), as::Future<int>>);
    static_assert(std::is_same_v<decltype(std::declval<as::testing::TestPromise<void>&>().future()), as::Future<void>>);
    SUCCEED();
}

// AS-TS-006
TEST_F(TestPromiseDeathTest, Given_FutureRequested_When_RequestedAgainThroughACopy_Then_ItAborts)
{
    const as::testing::TestPromise<int> promise;
    const auto copy = promise; // NOLINT(performance-unnecessary-copy-initialization)
    const auto future = promise.future();

    EXPECT_DEATH(std::ignore = copy.future(), "future");
}

// AS-TS-006
TEST_F(TestPromiseDeathTest, Given_Fulfilled_When_FulfilledAgainThroughACopy_Then_ItAborts)
{
    const as::testing::TestPromise<int> promise;
    const auto copy = promise; // NOLINT(performance-unnecessary-copy-initialization)
    promise.fulfill(1);

    EXPECT_DEATH(copy.fulfill(2), "fulfill");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
