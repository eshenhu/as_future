// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/future.h"
#include "as/promise.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <chrono>
#include <csignal>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

using as::detail::FutureAccess;

class PromiseDeathTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::testing_support::installStderrTestSink();
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
    }
};

template<typename T>
concept HasBlockingOrCancelMember = requires(T& value) { value.get(); } || requires(T& value) { value.wait(); } || requires(T& value) {
    value.waitFor(std::chrono::milliseconds{1});
} || requires(T& value) { value.cancel(); };

// TEST declares classes named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-FP-002
TEST(PromiseTest, Given_DefaultPromise_When_FutureIsTaken_Then_TheStateIsPending)
{
    const as::Promise<int> promise;

    const auto future = promise.future();

    EXPECT_FALSE(FutureAccess::state(future)->isReady());
    EXPECT_FALSE(FutureAccess::state(future)->isBroken());
}

// AS-FP-001
TEST(PromiseTest, Given_CopiesOfAPromise_When_OneFulfills_Then_TheFuturesCopiesSeeTheSameState)
{
    const as::Promise<int> promise;
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): shared state must stay tied to an explicit copy handle.
    const as::Promise<int> promiseCopy = promise;
    const auto future = promise.future();
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): shared state must stay tied to an explicit copy handle.
    const as::Future<int> futureCopy = future;

    promiseCopy.fulfill(5);

    EXPECT_EQ(FutureAccess::state(future), FutureAccess::state(futureCopy));
    EXPECT_TRUE(FutureAccess::state(futureCopy)->isReady());
    EXPECT_EQ(FutureAccess::state(futureCopy)->value(), 5);
}

// AS-FP-003
TEST(PromiseTest, Given_Promise_When_Fulfilled_Then_TheFutureIsReadyWithTheValue)
{
    const as::Promise<std::string> promise;
    const auto future = promise.future();

    promise.fulfill("hello");

    EXPECT_TRUE(FutureAccess::state(future)->isReady());
    EXPECT_EQ(FutureAccess::state(future)->value(), "hello");
}

// AS-FP-003
TEST(PromiseTest, Given_PromiseOfVoid_When_Fulfilled_Then_TheFutureIsReady)
{
    const as::Promise<void> promise;
    const auto future = promise.future();

    promise.fulfill();

    EXPECT_TRUE(FutureAccess::state(future)->isReady());
}

// AS-FP-003
TEST(PromiseTest, Given_MoveOnlyValue_When_Fulfilled_Then_ItIsMovedIntoTheState)
{
    const as::Promise<std::unique_ptr<int>> promise;
    const auto future = promise.future();

    promise.fulfill(std::make_unique<int>(9));

    EXPECT_EQ(*FutureAccess::state(future)->value(), 9);
}

// AS-FP-004
TEST(PromiseTest, Given_Promise_When_CalledLikeAFunction_Then_ItFulfills)
{
    const as::Promise<int> valuePromise;
    const as::Promise<void> voidPromise;
    const auto valueFuture = valuePromise.future();
    const auto voidFuture = voidPromise.future();

    valuePromise(11);
    voidPromise();

    EXPECT_EQ(FutureAccess::state(valueFuture)->value(), 11);
    EXPECT_TRUE(FutureAccess::state(voidFuture)->isReady());
}

// AS-FP-005
TEST_F(PromiseDeathTest, Given_FulfilledPromise_When_FulfilledAgainThroughACopy_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Promise<int> promise;
            // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): death test needs a second handle to the same promise.
            const as::Promise<int> copy = promise;
            promise.fulfill(1);
            copy.fulfill(2);
        },
        ::testing::KilledBySignal(SIGABRT), "fulfilled more than once");
}

// AS-FP-006
TEST_F(PromiseDeathTest, Given_FutureTaken_When_TakenAgainThroughACopy_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Promise<int> promise;
            // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): death test needs a second handle to the same promise.
            const as::Promise<int> copy = promise;
            const auto first = promise.future();
            const auto second = copy.future();
        },
        ::testing::KilledBySignal(SIGABRT), "future\\(\\) called more than once");
}

// AS-FP-016
TEST(FutureTest, Given_Value_When_ConvertedToAFuture_Then_ItIsReady)
{
    const as::Future<int> future = 42;
    const as::Future<std::string> text = std::string{"ready"};

    EXPECT_TRUE(FutureAccess::state(future)->isReady());
    EXPECT_EQ(FutureAccess::state(future)->value(), 42);
    EXPECT_EQ(FutureAccess::state(text)->value(), "ready");
}

// AS-FP-016
TEST(FutureTest, Given_FutureOfVoid_When_DefaultConstructed_Then_ItIsReady)
{
    const as::Future<void> future{};

    EXPECT_TRUE(FutureAccess::state(future)->isReady());
}

// AS-FP-016
TEST(FutureTest, Given_AFunctionReturningAFuture_When_ItReturnsAValue_Then_TheResultIsReady)
{
    const auto makeReady = []() -> as::Future<int> { return 7; };

    const auto future = makeReady();

    EXPECT_EQ(FutureAccess::state(future)->value(), 7);
}

// AS-FP-016
TEST(FutureTest, Given_MoveOnlyValue_When_ConvertedToAFuture_Then_ItIsReady)
{
    const as::Future<std::unique_ptr<int>> future = std::make_unique<int>(3);

    EXPECT_EQ(*FutureAccess::state(future)->value(), 3);
}

// AS-FP-024
TEST_F(PromiseDeathTest, Given_MovedFromPromise_When_Fulfilled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            as::Promise<int> promise;
            const as::Promise<int> target = std::move(promise);
            promise.fulfill(1); // NOLINT(bugprone-use-after-move): deliberate use-after-move contract check.
        },
        ::testing::KilledBySignal(SIGABRT), "used after it was moved from");
}

// AS-FP-024
TEST_F(PromiseDeathTest, Given_MovedFromPromise_When_FutureIsTaken_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            as::Promise<int> promise;
            const as::Promise<int> target = std::move(promise);
            std::ignore = promise.future(); // NOLINT(bugprone-use-after-move): deliberate use-after-move contract check.
        },
        ::testing::KilledBySignal(SIGABRT), "used after it was moved from");
}

// AS-FP-024
TEST(PromiseTest, Given_MovedFromPromise_When_AssignedAndDestroyed_Then_ItIsUsableAgain)
{
    as::Promise<int> promise;
    const as::Promise<int> target = std::move(promise);
    promise = as::Promise<int>{};

    const auto future = promise.future();
    promise.fulfill(4);

    EXPECT_EQ(FutureAccess::state(future)->value(), 4);
}

// AS-FP-025
TEST(PromiseTest, Given_PromiseFulfilledOnAnotherThread_When_TheThreadIsJoined_Then_TheFutureIsReadyWithTheValue)
{
    const as::Promise<int> promise;
    const auto future = promise.future();

    std::thread producer{[promise] { promise.fulfill(21); }};
    producer.join();

    EXPECT_TRUE(FutureAccess::state(future)->isReady());
    EXPECT_EQ(FutureAccess::state(future)->value(), 21);
}

// AS-BK-001
TEST(BrokenPromiseTest, Given_PendingState_When_TheLastPromiseDies_Then_TheStateIsBroken)
{
    auto promise = std::make_unique<as::Promise<int>>();
    const auto future = promise->future();

    promise.reset();

    EXPECT_TRUE(FutureAccess::state(future)->isBroken());
    EXPECT_FALSE(FutureAccess::state(future)->isReady());
}

// AS-BK-001
TEST(BrokenPromiseTest, Given_CopiesOfAPromise_When_OnlyOneDies_Then_TheStateStaysPending)
{
    auto promise = std::make_unique<as::Promise<int>>();
    const auto copy = std::make_unique<as::Promise<int>>(*promise);
    const auto future = promise->future();

    promise.reset();

    EXPECT_FALSE(FutureAccess::state(future)->isBroken());
    copy->fulfill(1);
    EXPECT_TRUE(FutureAccess::state(future)->isReady());
}

// AS-BK-001
TEST(BrokenPromiseTest, Given_FulfilledState_When_ThePromiseDies_Then_TheStateStaysReady)
{
    auto promise = std::make_unique<as::Promise<int>>();
    const auto future = promise->future();
    promise->fulfill(8);

    promise.reset();

    EXPECT_TRUE(FutureAccess::state(future)->isReady());
    EXPECT_FALSE(FutureAccess::state(future)->isBroken());
}

// AS-BK-001
TEST(BrokenPromiseTest, Given_FuturesGone_When_TheLastPromiseDiesUnfulfilled_Then_NothingHappens)
{
    {
        const as::Promise<void> promise;
        std::ignore = promise.future();
    }
    SUCCEED();
}

// AS-BK-014, AS-FP-023, AS-TS-009
TEST(FutureTest, Given_FutureAndPromise_When_Inspected_Then_TheyHaveNoBlockingOrCancelMember)
{
    static_assert(!HasBlockingOrCancelMember<as::Future<int>>);
    static_assert(!HasBlockingOrCancelMember<as::Future<void>>);
    static_assert(!HasBlockingOrCancelMember<as::Promise<int>>);
    SUCCEED();
}

// AS-FP-001
TEST(FutureTest, Given_HandleTypes_When_Inspected_Then_TheyAreCopyableAndMovable)
{
    static_assert(std::is_copy_constructible_v<as::Promise<int>>);
    static_assert(std::is_nothrow_move_constructible_v<as::Promise<int>>);
    static_assert(std::is_copy_constructible_v<as::Future<int>>);
    static_assert(std::is_nothrow_move_constructible_v<as::Future<int>>);
    SUCCEED();
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
