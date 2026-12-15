// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/signal.h"
#include "as/subscription.h"

#include <gtest/gtest.h>

#include <atomic>
#include <latch>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// TEST declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-SG-001
TEST(SignalTest, Given_SubscriberWithTwoArguments_When_Notified_Then_ItReceivesBothArguments)
{
    const as::Signal<int, std::string> signal;
    int receivedNumber = 0;
    std::string receivedText;
    const as::Subscription subscription = signal.subscribe([&](const int& number, const std::string& text) {
        receivedNumber = number;
        receivedText = text;
    });

    signal.notify(7, "seven");

    EXPECT_EQ(receivedNumber, 7);
    EXPECT_EQ(receivedText, "seven");
}

// AS-SG-001
TEST(SignalTest, Given_SignalWithoutArguments_When_Notified_Then_TheSubscriberRuns)
{
    const as::Signal<> signal;
    int calls = 0;
    const as::Subscription subscription = signal.subscribe([&] { ++calls; });

    signal.notify();

    EXPECT_EQ(calls, 1);
}

// AS-SG-001
TEST(SignalTest, Given_ArgumentWrittenAsConstReference_When_Notified_Then_ItBehavesAsTheValueType)
{
    const as::Signal<const int&> signal;
    int received = 0;
    const as::Subscription subscription = signal.subscribe([&](int value) { received = value; });

    signal.notify(3);

    EXPECT_EQ(received, 3);
}

// AS-SG-003
TEST(SignalTest, Given_Signal_When_Inspected_Then_NotifyReturnsVoidAndIsNoexcept)
{
    const as::Signal<int> signal;

    static_assert(std::is_void_v<decltype(signal.notify(1))>);
    static_assert(noexcept(signal.notify(1)));
    SUCCEED();
}

// AS-SG-003
TEST(SignalTest, Given_ThreeSubscribers_When_Notified_Then_TheyRunInSubscriptionOrder)
{
    const as::Signal<> signal;
    std::vector<int> order;
    const as::Subscription first = signal.subscribe([&] { order.push_back(1); });
    const as::Subscription second = signal.subscribe([&] { order.push_back(2); });
    const as::Subscription third = signal.subscribe([&] { order.push_back(3); });

    signal.notify();
    signal.notify();

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3, 1, 2, 3}));
}

// AS-SG-004
TEST(SignalTest, Given_SubscriberAddedDuringNotify_When_NotifiedAgain_Then_ItRunsOnlyFromTheNextNotification)
{
    const as::Signal<> signal;
    int lateCalls = 0;
    std::vector<as::Subscription> late;
    const as::Subscription adder = signal.subscribe([&] {
        if (late.empty()) {
            late.push_back(signal.subscribe([&] { ++lateCalls; }));
        }
    });

    signal.notify();
    EXPECT_EQ(lateCalls, 0);
    signal.notify();

    EXPECT_EQ(lateCalls, 1);
}

// AS-SG-004
TEST(SignalTest, Given_SubscriptionEndedBeforeNotify_When_Notified_Then_ItsSubscriberDoesNotRun)
{
    const as::Signal<> signal;
    int endedCalls = 0;
    int keptCalls = 0;
    as::Subscription ended = signal.subscribe([&] { ++endedCalls; });
    const as::Subscription kept = signal.subscribe([&] { ++keptCalls; });
    ended.reset();

    signal.notify();

    EXPECT_EQ(endedCalls, 0);
    EXPECT_EQ(keptCalls, 1);
}

// AS-SG-005
TEST(SignalTest, Given_SubscriberThatNotifiesAgain_When_Notified_Then_TheRecursionCompletes)
{
    const as::Signal<int> signal;
    std::vector<int> seen;
    const as::Subscription subscription = signal.subscribe([&](int depth) {
        seen.push_back(depth);
        if (depth < 3) {
            signal.notify(depth + 1);
        }
    });

    signal.notify(0);

    EXPECT_EQ(seen, (std::vector<int>{0, 1, 2, 3}));
}

// AS-SG-005
TEST(SignalTest, Given_SubscriberThatDestroysItsSignal_When_Notified_Then_TheProcessSurvives)
{
    auto signal = std::make_unique<as::Signal<>>();
    int calls = 0;
    const as::Subscription destroyer = signal->subscribe([&] {
        ++calls;
        signal.reset();
    });
    const as::Subscription bystander = signal->subscribe([] {});

    signal->notify();

    EXPECT_EQ(calls, 1);
    EXPECT_EQ(signal, nullptr);
}

// AS-SG-005
TEST(SignalTest, Given_SubscriberThatSubscribesAndEndsSubscriptions_When_Notified_Then_ThereIsNoDeadlock)
{
    const as::Signal<> signal;
    as::Subscription other = signal.subscribe([] {});
    std::vector<as::Subscription> added;
    const as::Subscription subscription = signal.subscribe([&] {
        other.reset();
        added.push_back(signal.subscribe([] {}));
    });

    signal.notify();

    EXPECT_FALSE(other);
    EXPECT_EQ(added.size(), 1U);
}

// AS-SG-006
TEST(SignalTest, Given_SynchronousSubscriber_When_NotifiedFromAnotherThread_Then_ItRunsOnThatThread)
{
    const as::Signal<> signal;
    std::thread::id subscriberThread;
    const as::Subscription subscription = signal.subscribe([&] { subscriberThread = std::this_thread::get_id(); });
    std::thread::id notifierThread;

    std::thread notifier([&] {
        notifierThread = std::this_thread::get_id();
        signal.notify();
    });
    notifier.join();

    EXPECT_EQ(subscriberThread, notifierThread);
    EXPECT_NE(subscriberThread, std::this_thread::get_id());
}

// AS-SG-014
TEST(SignalTest, Given_ThreadsNotifyingAndSubscribing_When_Joined_Then_EveryNotificationReachedTheSubscriber)
{
    constexpr int threadCount = 4;
    constexpr int notificationsPerThread = 500;
    const as::Signal<> signal;
    std::atomic<int> calls{0};
    const as::Subscription subscription = signal.subscribe([&] { ++calls; });
    std::vector<std::thread> threads;
    threads.reserve(threadCount);

    for (int i = 0; i < threadCount; ++i) {
        threads.emplace_back([&] {
            for (int round = 0; round < notificationsPerThread; ++round) {
                const as::Subscription extra = signal.subscribe([] {});
                signal.notify();
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(calls.load(), threadCount * notificationsPerThread);
}

// AS-SG-009
TEST(SignalTest, Given_DestroyedSignal_When_SubscriptionIsUsed_Then_ItIsValidAndInert)
{
    auto signal = std::make_unique<as::Signal<>>();
    int calls = 0;
    auto probe = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = probe;
    as::Subscription subscription = signal->subscribe([&calls, probe = std::move(probe)] { ++calls; });

    signal.reset();

    EXPECT_TRUE(subscription);
    subscription.reset();
    EXPECT_FALSE(subscription);
    EXPECT_TRUE(observer.expired());
    EXPECT_EQ(calls, 0);
}

// AS-SB-001
TEST(SubscriptionTest, Given_DefaultSubscription_When_Inspected_Then_ItIsEmpty)
{
    const as::Subscription subscription;

    EXPECT_FALSE(subscription);
}

// AS-SB-001
TEST(SubscriptionTest, Given_Subscription_When_Inspected_Then_ItIsMoveOnlyAndExplicitlyConvertible)
{
    static_assert(!std::is_copy_constructible_v<as::Subscription>);
    static_assert(!std::is_copy_assignable_v<as::Subscription>);
    static_assert(std::is_nothrow_move_constructible_v<as::Subscription>);
    static_assert(std::is_nothrow_move_assignable_v<as::Subscription>);
    static_assert(!std::is_convertible_v<as::Subscription, bool>);
    SUCCEED();
}

// AS-SB-001
TEST(SubscriptionTest, Given_ActiveSubscription_When_MovedFromOrReset_Then_OnlyTheHolderIsActive)
{
    const as::Signal<> signal;
    as::Subscription first = signal.subscribe([] {});
    EXPECT_TRUE(first);

    as::Subscription second = std::move(first);

    EXPECT_FALSE(first); // NOLINT(bugprone-use-after-move): a moved-from subscription is empty (AS-SB-001)
    EXPECT_TRUE(second);
    second.reset();
    EXPECT_FALSE(second);
}

// AS-SB-001
TEST(SubscriptionTest, Given_ActiveSubscription_When_MoveAssignedOver_Then_TheOverwrittenSubscriberStops)
{
    const as::Signal<> signal;
    int overwrittenCalls = 0;
    int assignedCalls = 0;
    as::Subscription target = signal.subscribe([&] { ++overwrittenCalls; });
    as::Subscription source = signal.subscribe([&] { ++assignedCalls; });

    target = std::move(source);
    signal.notify();

    EXPECT_EQ(overwrittenCalls, 0);
    EXPECT_EQ(assignedCalls, 1);
}

// AS-SB-002
TEST(SubscriptionTest, Given_ResetSubscription_When_Notified_Then_TheSubscriberDoesNotRun)
{
    const as::Signal<> signal;
    int calls = 0;
    as::Subscription subscription = signal.subscribe([&] { ++calls; });

    subscription.reset();
    signal.notify();

    EXPECT_EQ(calls, 0);
}

// AS-SB-002
TEST(SubscriptionTest, Given_DestroyedSubscription_When_Notified_Then_TheSubscriberDoesNotRun)
{
    const as::Signal<> signal;
    int calls = 0;
    {
        const as::Subscription subscription = signal.subscribe([&] { ++calls; });
    }

    signal.notify();

    EXPECT_EQ(calls, 0);
}

// AS-SB-002
TEST(SubscriptionTest, Given_IgnoredResultOfSubscribe_When_Notified_Then_TheSubscriberDoesNotRun)
{
    const as::Signal<> signal;
    int calls = 0;

    std::ignore = signal.subscribe([&] { ++calls; });
    signal.notify();

    EXPECT_EQ(calls, 0);
}

// AS-SB-003
TEST(SubscriptionTest, Given_IdleSubscriber_When_Reset_Then_ItsCapturesAreReleasedInTheCall)
{
    const as::Signal<> signal;
    auto probe = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = probe;
    as::Subscription subscription = signal.subscribe([probe = std::move(probe)] {});
    EXPECT_FALSE(observer.expired());

    subscription.reset();

    EXPECT_TRUE(observer.expired());
}

// AS-SB-003
TEST(SubscriptionTest, Given_SubscriberRunningOnAnotherThread_When_Reset_Then_ItReturnsAndTheCallFinishesFirst)
{
    const as::Signal<> signal;
    std::latch entered{1};
    std::latch release{1};
    auto probe = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = probe;
    as::Subscription subscription = signal.subscribe([&entered, &release, probe = std::move(probe)] {
        entered.count_down();
        release.wait();
    });
    std::thread notifier([&] { signal.notify(); });
    entered.wait();

    subscription.reset(); // does not wait for the running call
    const bool aliveWhileRunning = !observer.expired();
    release.count_down();
    notifier.join();

    EXPECT_TRUE(aliveWhileRunning);
    EXPECT_TRUE(observer.expired());
    EXPECT_FALSE(subscription);
}

// AS-SB-004
TEST(SubscriptionTest, Given_SubscriberThatResetsItsOwnSubscription_When_Notified_Then_TheRunningCallCompletes)
{
    const as::Signal<> signal;
    auto kept = std::make_shared<int>(5);
    int valueAfterReset = 0;
    int calls = 0;
    as::Subscription subscription;
    subscription = signal.subscribe([&subscription, &valueAfterReset, &calls, kept] {
        ++calls;
        subscription.reset();
        valueAfterReset = *kept; // the captures outlive the reset until the call returns
    });
    kept.reset();

    signal.notify();
    signal.notify();

    EXPECT_EQ(calls, 1);
    EXPECT_EQ(valueAfterReset, 5);
    EXPECT_FALSE(subscription);
}

// AS-SB-005
TEST(SubscriptionTest, Given_EmptyOrResetSubscription_When_ResetAgain_Then_ItIsANoOp)
{
    as::Subscription empty;
    const as::Signal<> signal;
    as::Subscription subscription = signal.subscribe([] {});

    empty.reset();
    subscription.reset();
    subscription.reset();

    EXPECT_FALSE(empty);
    EXPECT_FALSE(subscription);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
