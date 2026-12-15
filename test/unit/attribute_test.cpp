// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/attribute.h"
#include "as/context.h"
#include "as/subscription.h"
#include "as/testing/fixture.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

class AttributeTest : public as::testing::Test
{};

struct NotComparable
{
    int value = 0;
};

struct NotCopyable
{
    NotCopyable() = default;
    NotCopyable(const NotCopyable&) = delete;
    NotCopyable& operator=(const NotCopyable&) = delete;
    NotCopyable(NotCopyable&&) = default;
    NotCopyable& operator=(NotCopyable&&) = default;
    ~NotCopyable() = default;
    bool operator==(const NotCopyable&) const = default;
};

struct NoDefault
{
    explicit NoDefault(int v)
        : value(v)
    {}
    bool operator==(const NoDefault&) const = default;
    int value;
};

template<typename T>
concept CanInstantiate = requires { typename as::Attribute<T>; };

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-AB-001
TEST_F(AttributeTest, Given_ValueType_When_Checked_Then_ChangedIsASignalOfThatType)
{
    const as::Attribute<int> attribute;
    static_assert(std::is_same_v<decltype(attribute.changed), as::Signal<int>>);
    static_assert(CanInstantiate<int>);
    static_assert(CanInstantiate<std::string>);
    static_assert(!CanInstantiate<NotComparable>);
    static_assert(!CanInstantiate<NotCopyable>);
    SUCCEED();
}

// AS-AB-002
TEST_F(AttributeTest, Given_Attribute_When_Checked_Then_ItIsNeitherCopyableNorMovable)
{
    static_assert(!std::is_copy_constructible_v<as::Attribute<int>>);
    static_assert(!std::is_move_constructible_v<as::Attribute<int>>);
    static_assert(!std::is_copy_assignable_v<as::Attribute<int>>);
    static_assert(!std::is_move_assignable_v<as::Attribute<int>>);
    static_assert(std::is_default_constructible_v<as::Attribute<int>>);
    static_assert(!std::is_default_constructible_v<as::Attribute<NoDefault>>);
    static_assert(std::is_constructible_v<as::Attribute<NoDefault>, NoDefault>);
    SUCCEED();
}

// AS-AB-002
TEST_F(AttributeTest, Given_DefaultAndInitialValue_When_Constructed_Then_ValueIsTheInitialOne)
{
    const as::Attribute<int> defaulted;
    const as::Attribute<std::string> initial{"start"};

    EXPECT_EQ(defaulted.value(), 0);
    EXPECT_EQ(initial.value(), "start");
}

// AS-AB-003, AS-AB-004
TEST_F(AttributeTest, Given_NewValue_When_Set_Then_ValueReturnsACopyOfIt)
{
    as::Attribute<std::string> attribute{"a"};

    attribute.set("b");

    EXPECT_EQ(attribute.value(), "b");
}

// AS-AB-004
TEST_F(AttributeTest, Given_SameValue_When_Set_Then_NothingIsNotified)
{
    as::Attribute<int> attribute{1};
    int calls = 0;
    const as::Subscription subscription = attribute.changed.subscribe([&](int) { ++calls; });

    attribute.set(1);
    EXPECT_EQ(calls, 0);

    attribute.set(2);
    EXPECT_EQ(calls, 1);
}

// AS-AB-004
TEST_F(AttributeTest, Given_Subscriber_When_Set_Then_ItReceivesTheNewValueAndTheAttributeAlreadyHoldsIt)
{
    as::Attribute<int> attribute{1};
    int received = 0;
    int seenThroughValue = 0;
    const as::Subscription subscription = attribute.changed.subscribe([&](int value) {
        received = value;
        seenThroughValue = attribute.value();
    });

    attribute.set(5);

    EXPECT_EQ(received, 5);
    EXPECT_EQ(seenThroughValue, 5);
}

// AS-AB-004, AS-AB-003
TEST_F(AttributeTest, Given_SetOnAnotherThread_When_Joined_Then_ValueAndNotificationArrive)
{
    as::Attribute<int> attribute{1};
    int received = 0;
    const as::Subscription subscription = attribute.changed.subscribe([&](int value) { received = value; });
    {
        const std::jthread setter{[&] { attribute.set(8); }};
    }

    EXPECT_EQ(attribute.value(), 8);
    EXPECT_EQ(received, 8);
}

// AS-AB-005
TEST_F(AttributeTest, Given_Attribute_When_Subscribed_Then_FRunsInlineWithTheCurrentValueThenOnEachChange)
{
    as::Attribute<int> attribute{3};
    std::vector<int> received;

    const as::Subscription subscription = attribute.subscribe([&](int value) { received.push_back(value); });
    EXPECT_EQ(received, (std::vector<int>{3}));

    attribute.set(4);
    attribute.set(4);
    attribute.set(5);

    EXPECT_EQ(received, (std::vector<int>{3, 4, 5}));
}

// AS-AB-005
TEST_F(AttributeTest, Given_ResetSubscription_When_Set_Then_FIsNotRunAgain)
{
    as::Attribute<int> attribute{0};
    int calls = 0;
    as::Subscription subscription = attribute.subscribe([&](int) { ++calls; });
    subscription.reset();

    attribute.set(1);

    EXPECT_EQ(calls, 1);
}

// AS-AB-007
TEST_F(AttributeTest, Given_ChangedSubscribe_When_Subscribed_Then_ThereIsNoReplay)
{
    const as::Attribute<int> attribute{3};
    int calls = 0;

    const as::Subscription subscription = attribute.changed.subscribe([&](int) { ++calls; });

    EXPECT_EQ(calls, 0);
}

// AS-AB-006
TEST_F(AttributeTest, Given_Context_When_Subscribed_Then_CurrentValueIsPostedFirstThenEveryChangeInOrder)
{
    const as::Context context;
    as::Attribute<int> attribute{1};
    std::vector<int> received;
    attribute.subscribe(context, [&](int value) { received.push_back(value); });
    EXPECT_TRUE(received.empty());

    attribute.set(2);
    attribute.set(3);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(received, (std::vector<int>{1, 2, 3}));
}

// AS-AB-006, AS-SG-008
TEST_F(AttributeTest, Given_ContextualSubscriberOfAResetContext_When_Set_Then_ItIsNotRunAndCapturesAreReleased)
{
    as::Context context;
    as::Attribute<int> attribute{1};
    int calls = 0;
    auto capture = std::make_shared<int>(0);
    const std::weak_ptr<int> observer = capture;
    attribute.subscribe(context, [&calls, capture = std::move(capture)](int) { ++calls; });
    context.reset();

    attribute.set(2);
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(observer.expired());
    EXPECT_EQ(calls, 0);
}

// AS-AB-007
TEST_F(AttributeTest, Given_SubscriberThatSetsInsideTheReplay_When_Subscribed_Then_NoChangeIsLost)
{
    as::Attribute<int> attribute{1};
    std::vector<int> received;
    const as::Subscription subscription = attribute.subscribe([&](int value) {
        received.push_back(value);
        if (value == 1) {
            attribute.set(2);
        }
    });

    EXPECT_EQ(attribute.value(), 2);
    EXPECT_EQ(received, (std::vector<int>{1, 2}));
}

// AS-AB-009
TEST_F(AttributeTest, Given_SubscriberRunning_When_ItUsesTheAttribute_Then_NoLockIsHeld)
{
    as::Attribute<int> attribute{0};
    as::Subscription inner;
    int innerValue = -1;
    const as::Subscription subscription = attribute.changed.subscribe([&](int value) {
        innerValue = attribute.value();
        if (value == 1) {
            attribute.set(2);
            inner = attribute.subscribe([](int) {});
        }
    });

    attribute.set(1);

    EXPECT_EQ(attribute.value(), 2);
    EXPECT_TRUE(inner);
    EXPECT_EQ(innerValue, 2);
}

// AS-AB-009
TEST_F(AttributeTest, Given_ReplaySubscriber_When_ItDestroysItsOwnSubscription_Then_ItDoesNotDeadlock)
{
    as::Attribute<int> attribute{0};
    as::Subscription subscription;
    subscription = attribute.subscribe([&](int) { subscription.reset(); });

    attribute.set(1);

    SUCCEED();
}

// AS-AB-008: a single thread gets its changes in order.
TEST_F(AttributeTest, Given_SingleThreadSetting_When_Notified_Then_SynchronousSubscriberSeesTheOrder)
{
    as::Attribute<int> attribute{0};
    std::vector<int> received;
    const as::Subscription subscription = attribute.subscribe([&](int value) { received.push_back(value); });

    for (int i = 1; i <= 5; ++i) {
        attribute.set(i);
    }

    EXPECT_EQ(received, (std::vector<int>{0, 1, 2, 3, 4, 5}));
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
