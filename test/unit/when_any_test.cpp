// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/composition.h"
#include "as/context.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "as/testing/test_promise.h"
#include "as/testing/tracer.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

class WhenAnyTest : public as::testing::Test
{};

void processAll()
{
    std::ignore = as::testing::processEvents();
}

template<typename... Fs>
concept CanWhenAny = requires(const as::Context& context, Fs... futures) { as::whenAny(context, std::move(futures)...); };

// AS-CM-004 and AS-CM-016: the static_assert stays; the compile-fail tests are in test/compile_fail.
static_assert(CanWhenAny<as::Future<int>>);
static_assert(CanWhenAny<as::Future<int>, as::Future<void>, as::Future<int>>);
static_assert(!CanWhenAny<>);
static_assert(!CanWhenAny<as::Future<as::Future<int>>>);
static_assert(!CanWhenAny<as::Future<int>, as::Future<as::Future<void>>>);
static_assert(std::is_same_v<decltype(as::whenAny(std::declval<const as::Context&>(), std::declval<as::Future<int>>(),
                                                  std::declval<as::Future<void>>())),
                             as::Future<std::variant<int, std::monostate>>>);

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CM-005
TEST_F(WhenAnyTest, Given_PendingInputs_When_SecondFulfilledFirst_Then_VariantHoldsItAtItsIndexAndLaterIsIgnored)
{
    const as::Context context;
    const as::testing::TestPromise<int> first;
    const as::testing::TestPromise<std::string> second;
    std::optional<std::variant<int, std::string>> received;
    int calls = 0;

    std::ignore = as::whenAny(context, first.future(), second.future()).then(context, [&](std::variant<int, std::string> value) {
        received = std::move(value);
        ++calls;
    });
    second.fulfill("two");
    processAll();
    first.fulfill(1);
    processAll();

    EXPECT_EQ(received, (std::make_optional<std::variant<int, std::string>>(std::in_place_index<1>, "two")));
    EXPECT_EQ(calls, 1);
}

// AS-CM-005
TEST_F(WhenAnyTest, Given_VoidInput_When_Fulfilled_Then_VariantHoldsMonostate)
{
    const as::Context context;
    const as::testing::TestPromise<void> signal;
    const as::testing::TestPromise<int> other;
    std::optional<std::size_t> index;

    std::ignore = as::whenAny(context, signal.future(), other.future()).then(context, [&](const std::variant<std::monostate, int>& value) {
        index = value.index();
    });
    signal.fulfill();
    processAll();

    EXPECT_EQ(index, std::optional<std::size_t>{0});
}

// AS-CM-006
TEST_F(WhenAnyTest, Given_SeveralReadyInputs_When_WhenAny_Then_FirstInArgumentOrderWins)
{
    const as::Context context;
    std::optional<std::variant<int, int, int>> received;

    std::ignore = as::whenAny(context, as::Future<int>{1}, as::Future<int>{2}, as::Future<int>{3})
                      .then(context, [&](std::variant<int, int, int> value) { received = value; });
    processAll();

    EXPECT_EQ(received, (std::make_optional<std::variant<int, int, int>>(std::in_place_index<0>, 1)));
}

// AS-CM-007
TEST_F(WhenAnyTest, Given_AllInputsFulfilledBeforeProcessEvents_When_Processed_Then_ResultIsFulfilledExactlyOnce)
{
    const as::Context context;
    const as::testing::TestPromise<int> first;
    const as::testing::TestPromise<int> second;
    const as::testing::TestPromise<int> third;
    int calls = 0;

    std::ignore =
        as::whenAny(context, first.future(), second.future(), third.future()).then(context, [&calls](const std::variant<int, int, int>&) {
            ++calls;
        });
    first.fulfill(1);
    second.fulfill(2);
    third.fulfill(3);
    EXPECT_EQ(calls, 0);
    processAll();

    EXPECT_EQ(calls, 1);
}

// AS-CM-017
TEST_F(WhenAnyTest, Given_OneBrokenInput_When_OtherFulfilledLater_Then_TheFulfilledOneWins)
{
    const as::Context context;
    std::optional<as::Promise<int>> broken{std::in_place};
    const as::testing::TestPromise<std::string> later;
    std::optional<std::variant<int, std::string>> received;

    std::ignore = as::whenAny(context, broken->future(), later.future()).then(context, [&](std::variant<int, std::string> value) {
        received = std::move(value);
    });
    broken.reset();
    processAll();
    EXPECT_FALSE(received.has_value());
    later.fulfill("late");
    processAll();

    EXPECT_EQ(received, (std::make_optional<std::variant<int, std::string>>(std::in_place_index<1>, "late")));
}

// AS-CM-017
TEST_F(WhenAnyTest, Given_AllInputsBroken_When_WhenAny_Then_ResultIsBrokenAndDownstreamCaptureIsReleased)
{
    const as::Context context;
    std::optional<as::Promise<int>> first{std::in_place};
    std::optional<as::Promise<int>> second{std::in_place};
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    bool ran = false;

    std::ignore = as::whenAny(context, first->future(), second->future())
                      .then(context, [&ran, tracer = std::move(*tracer)](const std::variant<int, int>&) { ran = true; });
    tracer.reset();
    first.reset();
    processAll();
    EXPECT_FALSE(stats.allDestroyed());
    second.reset();
    processAll();

    EXPECT_FALSE(ran);
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-CM-017
TEST_F(WhenAnyTest, Given_PendingInputs_When_ContextStops_Then_ResultIsBrokenAndDownstreamCaptureIsReleased)
{
    const as::testing::TestPromise<int> first;
    const as::testing::TestPromise<int> second;
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    {
        const as::Context context;
        std::ignore = as::whenAny(context, first.future(), second.future())
                          .then(context, [tracer = std::move(*tracer)](const std::variant<int, int>&) {});
        tracer.reset();
        processAll();
        EXPECT_FALSE(stats.allDestroyed());
    }
    EXPECT_TRUE(stats.allDestroyed());
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
