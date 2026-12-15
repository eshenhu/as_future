// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/executor.h"
#include "as/signal.h"
#include "as/subscription.h"
#include "as/testing/fixture.h"

#include <gtest/gtest.h>

#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

template<typename Arg, typename F>
concept CanSubscribeInContext =
    requires(const as::Signal<Arg>& signal, const as::Context& context, F f) { signal.subscribe(context, std::move(f)); };

class SignalContextTest : public as::testing::Test
{};

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-SG-007
TEST_F(SignalContextTest, Given_ContextualSubscriber_When_Notified_Then_ItRunsOnlyAfterProcessEvents)
{
    const as::Context context;
    const as::Signal<int> signal;
    int received = 0;
    signal.subscribe(context, [&](int value) { received = value; });

    signal.notify(5);
    EXPECT_EQ(received, 0);

    std::ignore = as::testing::processEvents();
    EXPECT_EQ(received, 5);
}

// AS-SG-007
TEST_F(SignalContextTest, Given_NotifyOnTheExecutorThread_When_Notified_Then_TheSubscriberStillRunsDeferred)
{
    const as::Context context;
    const as::Signal<> signal;
    std::vector<std::string> order;
    signal.subscribe(context, [&] { order.emplace_back("subscriber"); });
    context.post([&] {
        signal.notify();
        order.emplace_back("after notify");
    });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(order, (std::vector<std::string>{"after notify", "subscriber"}));
}

// AS-SG-007
TEST_F(SignalContextTest, Given_NotifyFromAnotherThread_When_Processed_Then_TheSubscriberRunsOnTheExecutor)
{
    const as::Context context;
    const as::Signal<int> signal;
    bool onExecutor = false;
    signal.subscribe(context, [&](int) { onExecutor = context.isThisThread(); });
    {
        const std::jthread notifier{[&] { signal.notify(1); }};
    }
    EXPECT_FALSE(onExecutor);

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(onExecutor);
}

// AS-SG-007
TEST_F(SignalContextTest, Given_TemporaryArgument_When_NotifiedAndProcessed_Then_TheSubscriberGetsADecayedCopy)
{
    const as::Context context;
    const as::Signal<const std::string&> signal;
    std::string received;
    signal.subscribe(context, [&](const std::string& text) { received = text; });
    {
        const std::string temporary = "temporary";
        signal.notify(temporary);
    }

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, "temporary");
}

// AS-SG-007
TEST_F(SignalContextTest, Given_SeveralNotifications_When_Processed_Then_TheyRunInOrder)
{
    const as::Context context;
    const as::Signal<int> signal;
    std::vector<int> received;
    signal.subscribe(context, [&](int value) { received.push_back(value); });

    signal.notify(1);
    signal.notify(2);
    signal.notify(3);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, (std::vector<int>{1, 2, 3}));
}

// AS-SG-007
TEST_F(SignalContextTest, Given_SynchronousAndContextualSubscribers_When_Notified_Then_BothRunInSubscriptionOrder)
{
    const as::Context context;
    const as::Signal<> signal;
    std::vector<std::string> order;
    signal.subscribe(context, [&] { order.emplace_back("contextual"); });
    const as::Subscription subscription = signal.subscribe([&] { order.emplace_back("synchronous"); });

    signal.notify();
    order.emplace_back("notified");
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(order, (std::vector<std::string>{"synchronous", "notified", "contextual"}));
}

// AS-SG-007: a callable that does not fit the signal does not compile.
TEST_F(SignalContextTest, Given_CallableThatDoesNotFit_When_Checked_Then_ContextSubscribeIsNotAvailable)
{
    static_assert(CanSubscribeInContext<int, decltype([](int) {})>);
    static_assert(!CanSubscribeInContext<int, decltype([](const std::string&) {})>);
    static_assert(!CanSubscribeInContext<int, decltype([](int, int) {})>);
    static_assert(!CanSubscribeInContext<int, int>);
    static_assert(
        std::is_void_v<decltype(std::declval<const as::Signal<int>&>().subscribe(std::declval<const as::Context&>(), [](int) {}))>);
    SUCCEED();
}

// AS-SG-008, AS-CX-015
TEST_F(SignalContextTest, Given_NotificationPosted_When_ContextResets_Then_TheSubscriberNeverRunsAndCapturesAreReleased)
{
    as::Context context;
    const as::Signal<int> signal;
    int calls = 0;
    auto capture = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = capture;
    signal.subscribe(context, [&calls, capture = std::move(capture)](int) { ++calls; });
    signal.notify(1);

    context.reset();

    EXPECT_TRUE(observer.expired());
    std::ignore = as::testing::processEvents();
    EXPECT_EQ(calls, 0);
}

// AS-SG-008, AS-CX-015
TEST_F(SignalContextTest, Given_StoppedContext_When_NotifiedAgain_Then_NothingIsPosted)
{
    auto context = std::make_unique<as::Context>();
    const std::shared_ptr<as::Executor> executor = context->executor();
    const as::Signal<> signal;
    int calls = 0;
    signal.subscribe(*context, [&] { ++calls; });
    context.reset();

    signal.notify();

    EXPECT_FALSE(as::testing::processEvents());
    EXPECT_EQ(calls, 0);
}

// AS-SG-008
TEST_F(SignalContextTest, Given_ResetContext_When_ItSubscribesAgain_Then_OnlyTheNewSubscriberRuns)
{
    as::Context context;
    const as::Signal<> signal;
    int oldCalls = 0;
    int newCalls = 0;
    signal.subscribe(context, [&] { ++oldCalls; });
    context.reset();
    signal.subscribe(context, [&] { ++newCalls; });

    signal.notify();
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(oldCalls, 0);
    EXPECT_EQ(newCalls, 1);
}

// AS-SG-010, AS-SG-008: the entry of a stopped context keeps the state of its context, and with it the executor. The
// reference count of the executor shows when the entry is removed.
TEST_F(SignalContextTest, Given_StoppedContext_When_TheNextNotifyRuns_Then_TheEntryIsRemoved)
{
    const auto& executor = as::Executor::thisThread();
    const long baseline = executor.use_count();
    const as::Signal<> signal;
    {
        const as::Context stoppedContext{executor};
        signal.subscribe(stoppedContext, [] {});
    }
    EXPECT_EQ(executor.use_count(), baseline + 1);

    signal.notify();

    EXPECT_EQ(executor.use_count(), baseline);
}

// AS-SG-010, AS-SG-008
TEST_F(SignalContextTest, Given_StoppedContext_When_TheNextSubscribeRuns_Then_TheEntryIsRemoved)
{
    const auto& executor = as::Executor::thisThread();
    const as::Context liveContext{executor};
    const long baseline = executor.use_count();
    const as::Signal<> signal;
    {
        const as::Context stoppedContext{executor};
        signal.subscribe(stoppedContext, [] {});
    }
    EXPECT_EQ(executor.use_count(), baseline + 1);

    signal.subscribe(liveContext, [] {});

    EXPECT_EQ(executor.use_count(), baseline);
}

// AS-SG-010: a live context is not removed.
TEST_F(SignalContextTest, Given_LiveContextAndStoppedContext_When_Notified_Then_OnlyTheLiveOneRuns)
{
    const as::Signal<> signal;
    const as::Context liveContext;
    int liveCalls = 0;
    signal.subscribe(liveContext, [&] { ++liveCalls; });
    {
        const as::Context stoppedContext;
        signal.subscribe(stoppedContext, [] {});
    }

    signal.notify();
    signal.notify();
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(liveCalls, 2);
}

// AS-SG-009
TEST_F(SignalContextTest, Given_NotificationPosted_When_TheSignalIsDestroyed_Then_ItIsStillDelivered)
{
    const as::Context context;
    int received = 0;
    {
        const as::Signal<int> signal;
        signal.subscribe(context, [&](int value) { received = value; });
        signal.notify(9);
    }

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, 9);
}

// AS-SG-009
TEST_F(SignalContextTest, Given_DestroyedSignal_When_ProcessingLater_Then_NothingNewIsPostedAndCapturesAreReleased)
{
    const as::Context context;
    auto capture = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = capture;
    {
        const as::Signal<> signal;
        signal.subscribe(context, [capture = std::move(capture)] {});
    }

    EXPECT_TRUE(observer.expired());
}

// AS-SG-013
TEST_F(SignalContextTest, Given_ThrowingContextualSubscriber_When_Processed_Then_TheExecutorHandlerReceivesTheException)
{
    const as::Context context;
    const as::Signal<> signal;
    bool handled = false;
    as::Executor::thisThread()->setExceptionHandler([&handled](const std::exception_ptr&) { handled = true; });
    signal.subscribe(context, [] { throw std::runtime_error{"boom"}; });

    signal.notify();
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(handled);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
