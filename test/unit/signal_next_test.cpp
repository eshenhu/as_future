// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/signal.h"
#include "as/subscription.h"
#include "as/testing/fixture.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

class SignalNextTest : public as::testing::Test
{};

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-SG-011
TEST_F(SignalNextTest, Given_SignalWithoutArguments_When_NextAndNotified_Then_FutureIsReadyWithVoid)
{
    const as::Context context;
    const as::Signal<> signal;
    int calls = 0;
    std::ignore = signal.next().then(context, [&] { ++calls; });

    signal.notify();
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(calls, 1);
}

// AS-SG-011
TEST_F(SignalNextTest, Given_SignalWithOneArgument_When_NextAndNotified_Then_FutureIsReadyWithTheValue)
{
    const as::Context context;
    const as::Signal<int> signal;
    static_assert(std::is_same_v<decltype(signal.next()), as::Future<int>>);
    int received = 0;
    std::ignore = signal.next().then(context, [&](int value) { received = value; });

    signal.notify(42);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, 42);
}

// AS-SG-011
TEST_F(SignalNextTest, Given_ArgumentWrittenAsConstReference_When_Next_Then_TheFutureHoldsTheValueType)
{
    const as::Signal<const std::string&> signal;
    static_assert(std::is_same_v<decltype(signal.next()), as::Future<std::string>>);
    SUCCEED();
}

// AS-SG-011
TEST_F(SignalNextTest, Given_SignalWithTwoArguments_When_NextAndNotified_Then_FutureIsReadyWithATuple)
{
    const as::Context context;
    const as::Signal<int, std::string> signal;
    static_assert(std::is_same_v<decltype(signal.next()), as::Future<std::tuple<int, std::string>>>);
    std::tuple<int, std::string> received;
    std::ignore = signal.next().then(context, [&](std::tuple<int, std::string> value) { received = std::move(value); });

    signal.notify(7, "seven");
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, (std::tuple<int, std::string>{7, "seven"}));
}

// AS-SG-011: no replay.
TEST_F(SignalNextTest, Given_EarlierNotification_When_NextIsCalled_Then_ItWaitsForALaterOne)
{
    const as::Context context;
    const as::Signal<int> signal;
    signal.notify(1);
    int received = 0;
    std::ignore = signal.next().then(context, [&](int value) { received = value; });

    std::ignore = as::testing::processEvents();
    EXPECT_EQ(received, 0);

    signal.notify(2);
    std::ignore = as::testing::processEvents();
    EXPECT_EQ(received, 2);
}

// AS-SG-011: the first notification that starts after the call.
TEST_F(SignalNextTest, Given_NextCalledInsideANotification_When_ItRuns_Then_ItWaitsForTheFollowingOne)
{
    const as::Context context;
    const as::Signal<int> signal;
    int received = 0;
    std::vector<as::Future<int>> futures;
    const as::Subscription subscription = signal.subscribe([&](int) {
        if (futures.empty()) {
            futures.push_back(signal.next());
        }
    });
    signal.notify(1);
    ASSERT_EQ(futures.size(), 1U);
    std::ignore = futures.front().then(context, [&](int value) { received = value; });

    std::ignore = as::testing::processEvents();
    EXPECT_EQ(received, 0);

    signal.notify(2);
    std::ignore = as::testing::processEvents();
    EXPECT_EQ(received, 2);
}

// AS-SG-011
TEST_F(SignalNextTest, Given_SeveralNextFutures_When_NotifiedOnce_Then_AllBecomeReady)
{
    const as::Context context;
    const as::Signal<int> signal;
    std::vector<int> received;
    std::ignore = signal.next().then(context, [&](int value) { received.push_back(value); });
    std::ignore = signal.next().then(context, [&](int value) { received.push_back(value * 10); });

    signal.notify(3);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, (std::vector<int>{3, 30}));
}

// AS-SG-011: each notification fulfils a future only once, and the internal subscriber is removed afterwards.
TEST_F(SignalNextTest, Given_NextFuture_When_NotifiedTwice_Then_OnlyTheFirstNotificationFulfilsIt)
{
    const as::Context context;
    const as::Signal<int> signal;
    std::vector<int> received;
    std::ignore = signal.next().then(context, [&](int value) { received.push_back(value); });

    signal.notify(1);
    signal.notify(2);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, (std::vector<int>{1}));
}

// AS-SG-011: the internal subscriber of a fulfilled future does not stay in the signal.
TEST_F(SignalNextTest, Given_FulfilledNextFuture_When_TheSignalNotifiesAgain_Then_ItsEntryIsRemoved)
{
    const as::Context context;
    const as::Signal<> signal;
    auto capture = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = capture;
    std::ignore = signal.next().then(context, [capture = std::move(capture)] {});
    signal.notify();
    std::ignore = as::testing::processEvents();

    signal.notify();

    EXPECT_TRUE(observer.expired());
}

// AS-SG-012
TEST_F(SignalNextTest, Given_PendingNextFuture_When_TheSignalIsDestroyed_Then_TheFutureIsBroken)
{
    const as::Context context;
    int calls = 0;
    auto capture = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = capture;
    {
        const as::Signal<int> signal;
        std::ignore = signal.next().then(context, [&calls, capture = std::move(capture)](int) { ++calls; });
        EXPECT_FALSE(observer.expired());
    }

    EXPECT_TRUE(observer.expired());
    std::ignore = as::testing::processEvents();
    EXPECT_EQ(calls, 0);
}

// AS-SG-012
TEST_F(SignalNextTest, Given_DroppedNextFuture_When_Notified_Then_TheSignalIsUnaffected)
{
    const as::Signal<int> signal;
    int calls = 0;
    const as::Subscription subscription = signal.subscribe([&](int) { ++calls; });
    {
        std::ignore = signal.next();
    }

    signal.notify(1);
    signal.notify(2);

    EXPECT_EQ(calls, 2);
}

// AS-SG-012
TEST_F(SignalNextTest, Given_NextFutureWithoutContinuation_When_NotifiedAndDestroyed_Then_NothingHappens)
{
    std::optional<as::Future<int>> future;
    {
        const as::Signal<int> signal;
        future = signal.next();
        signal.notify(1);
    }
    SUCCEED();
}

// AS-SG-012
TEST_F(SignalNextTest, Given_NextFuture_When_TheSignalIsDestroyedBeforeAContinuationIsAttached_Then_ItNeverRuns)
{
    const as::Context context;
    std::optional<as::Future<void>> future;
    {
        const as::Signal<> signal;
        future = signal.next();
    }
    bool ran = false;
    std::ignore = future->then(context, [&] { ran = true; });

    std::ignore = as::testing::processEvents();

    EXPECT_FALSE(ran);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
