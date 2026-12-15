// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <csignal>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

using as::detail::FutureAccess;

class MapTest : public as::testing::Test
{};

class MapDeathTest : public as::testing::Test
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

template<typename Future, typename F>
concept CanMap = requires(const Future& future, F f) { future.map(std::move(f)); };

// TEST_F declares classes named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-FP-020
TEST_F(MapTest, Given_PendingFuture_When_Fulfilled_Then_MapRunsInlineInFulfill)
{
    const as::Promise<int> promise;
    int seen = 0;
    const auto mapped = promise.future().map([&seen](int value) noexcept {
        seen = value;
        return value * 2;
    });

    EXPECT_EQ(seen, 0);
    promise.fulfill(4);

    EXPECT_EQ(seen, 4);
    EXPECT_EQ(FutureAccess::state(mapped)->value(), 8);
}

// AS-FP-020
TEST_F(MapTest, Given_ReadyFuture_When_Map_Then_ItRunsInlineBeforeMapReturns)
{
    const as::Future<int> ready = 5;
    int seen = 0;

    const auto mapped = ready.map([&seen](int value) noexcept {
        seen = value;
        return std::to_string(value);
    });

    EXPECT_EQ(seen, 5);
    EXPECT_EQ(FutureAccess::state(mapped)->value(), "5");
}

// AS-FP-020
TEST_F(MapTest, Given_Map_When_CheckingTheResultType_Then_ItFollowsTheCallable)
{
    static_assert(std::is_same_v<decltype(std::declval<as::Future<void>>().map([]() noexcept {})), as::Future<void>>);
    static_assert(std::is_same_v<decltype(std::declval<as::Future<int>>().map([](int) noexcept { return 1.5; })), as::Future<double>>);
    SUCCEED();
}

// AS-FP-020
TEST_F(MapTest, Given_VoidFuture_When_Map_Then_ItTakesNoArgumentAndReturnsFutureVoid)
{
    const as::Promise<void> promise;
    bool ran = false;
    const auto mapped = promise.future().map([&ran]() noexcept { ran = true; });

    promise.fulfill();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(FutureAccess::state(mapped)->isReady());
}

// AS-FP-020
TEST_F(MapTest, Given_FulfillOnAnotherThread_When_Map_Then_ItRunsOnThatThread)
{
    const as::Promise<int> promise;
    std::thread::id mapThread;
    std::ignore = promise.future().map([&mapThread](int) noexcept { mapThread = std::this_thread::get_id(); });
    std::thread::id fulfillThread;

    std::thread worker{[&] {
        fulfillThread = std::this_thread::get_id();
        promise.fulfill(1);
    }};
    worker.join();

    EXPECT_EQ(mapThread, fulfillThread);
    EXPECT_NE(mapThread, std::this_thread::get_id());
}

// AS-FP-020
TEST_F(MapTest, Given_MapChain_When_Fulfilled_Then_AllStagesRunInline)
{
    const as::Promise<int> promise;
    const auto last = promise.future().map([](int value) noexcept { return value + 1; }).map([](int value) noexcept { return value * 10; });

    promise.fulfill(1);

    EXPECT_EQ(FutureAccess::state(last)->value(), 20);
}

// AS-FP-021
TEST_F(MapTest, Given_MapAfterThen_When_Run_Then_ItRunsOnTheExecutorThreadOfThatContext)
{
    const as::Context context;
    const as::Promise<int> promise;
    bool onExecutor = false;
    bool mapRan = false;
    std::ignore = promise.future().then(context, [](int value) { return value; }).map([&](int) noexcept {
        onExecutor = context.executor()->isThisThread();
        mapRan = true;
    });

    promise.fulfill(1);
    EXPECT_FALSE(mapRan);
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(mapRan);
    EXPECT_TRUE(onExecutor);
}

// AS-FP-022
TEST_F(MapTest, Given_CallableThatMayThrow_When_CheckingMap_Then_ItDoesNotCompile)
{
    static_assert(CanMap<as::Future<int>, int (*)(int) noexcept>);
    static_assert(!CanMap<as::Future<int>, int (*)(int)>);
    static_assert(CanMap<as::Future<void>, void (*)() noexcept>);
    static_assert(!CanMap<as::Future<void>, void (*)()>);
    static_assert(!CanMap<as::Future<int>, void (*)() noexcept>);
    SUCCEED();
}

// AS-BK-016
TEST_F(MapTest, Given_PendingMap_When_PromiseDiesOnAnotherThread_Then_CapturesDieOnThatThread)
{
    std::thread::id releasedOn;
    auto promise = std::make_unique<as::Promise<int>>();
    {
        // The deleter runs when the last copy of the guard is destroyed: it records the thread that releases the captures.
        std::shared_ptr<void> guard{nullptr, [&releasedOn](void*) { releasedOn = std::this_thread::get_id(); }};
        std::ignore = promise->future().map([guard = std::move(guard)](int) noexcept {});
    }
    std::thread::id breakingThread;

    std::thread worker{[&] {
        breakingThread = std::this_thread::get_id();
        promise.reset();
    }};
    worker.join();

    EXPECT_NE(breakingThread, std::this_thread::get_id());
    EXPECT_EQ(releasedOn, breakingThread);
}

// AS-BK-016, AS-BK-001
TEST_F(MapTest, Given_PendingMap_When_LastPromiseDies_Then_CapturesAreReleasedAndMapNeverRuns)
{
    std::weak_ptr<int> observer;
    bool ran = false;
    auto promise = std::make_unique<as::Promise<int>>();
    {
        auto owner = std::make_shared<int>(0);
        observer = owner;
        std::ignore = promise->future().map([&ran, owner = std::move(owner)](int) noexcept { ran = true; });
    }
    EXPECT_FALSE(observer.expired());

    promise.reset();

    EXPECT_TRUE(observer.expired());
    EXPECT_FALSE(ran);
}

// AS-BK-016, AS-BK-002
TEST_F(MapTest, Given_MapChain_When_PromiseDies_Then_DownstreamIsBroken)
{
    auto promise = std::make_unique<as::Promise<int>>();
    const auto last = promise->future().map([](int value) noexcept { return value; }).map([](int value) noexcept { return value; });

    promise.reset();

    EXPECT_TRUE(FutureAccess::state(last)->isBroken());
}

// AS-BK-007
TEST_F(MapTest, Given_BrokenState_When_Map_Then_CallableIsReleasedAndTheResultIsBroken)
{
    std::weak_ptr<int> observer;
    std::optional<as::Future<int>> future;
    {
        const as::Promise<int> promise;
        future = promise.future();
    }
    auto owner = std::make_shared<int>(0);
    observer = owner;

    const auto mapped = future->map([owner = std::move(owner)](int value) noexcept { return value; });

    EXPECT_TRUE(observer.expired());
    EXPECT_TRUE(FutureAccess::state(mapped)->isBroken());
}

// AS-FP-013
TEST_F(MapDeathTest, Given_FutureWithMap_When_MapIsCalledAgain_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Promise<int> promise;
            const auto future = promise.future();
            std::ignore = future.map([](int) noexcept {});
            std::ignore = future.map([](int) noexcept {});
        },
        ::testing::KilledBySignal(SIGABRT), "only one continuation");
}

// AS-FP-013
TEST_F(MapDeathTest, Given_FutureWithThen_When_MapIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Context context;
            const as::Promise<int> promise;
            const auto future = promise.future();
            std::ignore = future.then(context, [](int) {});
            std::ignore = future.map([](int) noexcept {});
        },
        ::testing::KilledBySignal(SIGABRT), "only one continuation");
}

// AS-FP-013
TEST_F(MapDeathTest, Given_FutureWithMap_When_ThenIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Context context;
            const as::Promise<int> promise;
            const auto future = promise.future();
            std::ignore = future.map([](int) noexcept {});
            std::ignore = future.then(context, [](int) {});
        },
        ::testing::KilledBySignal(SIGABRT), "only one continuation");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
