// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/composition.h"
#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "as/testing/test_promise.h"
#include "as/testing/tracer.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

class WhenAllTest : public as::testing::Test
{};

void processAll()
{
    std::ignore = as::testing::processEvents();
}

template<typename... Fs>
concept CanWhenAll = requires(const as::Context& context, Fs... futures) { as::whenAll(context, std::move(futures)...); };

// AS-CM-004 and AS-CM-016: the static_assert stays; the compile-fail tests are in test/compile_fail.
static_assert(CanWhenAll<as::Future<int>>);
static_assert(CanWhenAll<as::Future<int>, as::Future<void>, as::Future<std::string>>);
static_assert(!CanWhenAll<>);
static_assert(!CanWhenAll<as::Future<as::Future<int>>>);
static_assert(!CanWhenAll<as::Future<int>, as::Future<as::Future<void>>>);
static_assert(std::is_same_v<decltype(as::whenAll(std::declval<const as::Context&>(), std::declval<as::Future<int>>(),
                                                  std::declval<as::Future<void>>())),
                             as::Future<std::tuple<int, std::monostate>>>);

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CM-001
TEST_F(WhenAllTest, Given_InputsFulfilledOutOfOrder_When_WhenAll_Then_TupleIsInArgumentOrder)
{
    const as::Context context;
    const as::testing::TestPromise<int> first;
    const as::testing::TestPromise<std::string> second;
    const as::testing::TestPromise<double> third;
    std::optional<std::tuple<int, std::string, double>> received;

    std::ignore = as::whenAll(context, first.future(), second.future(), third.future())
                      .then(context, [&received](std::tuple<int, std::string, double> values) { received = std::move(values); });
    third.fulfill(2.5);
    first.fulfill(1);
    processAll();
    EXPECT_FALSE(received.has_value());
    second.fulfill("two");
    processAll();

    EXPECT_EQ(received, std::make_optional(std::tuple<int, std::string, double>{1, "two", 2.5}));
}

// AS-CM-001
TEST_F(WhenAllTest, Given_VoidInput_When_WhenAll_Then_ItContributesMonostate)
{
    const as::Context context;
    const as::testing::TestPromise<void> signal;
    std::optional<std::tuple<std::monostate, int>> received;

    std::ignore =
        as::whenAll(context, signal.future(), as::Future<int>{7}).then(context, [&received](std::tuple<std::monostate, int> values) {
            received = values;
        });
    signal.fulfill();
    processAll();

    EXPECT_EQ(received, (std::make_optional<std::tuple<std::monostate, int>>(std::monostate{}, 7)));
}

// AS-CM-001
TEST_F(WhenAllTest, Given_MoveOnlyResults_When_WhenAll_Then_TheyAreMovedWithoutCopies)
{
    const as::Context context;
    const as::testing::TestPromise<std::unique_ptr<int>> first;
    const as::testing::TestPromise<as::testing::MoveTracer> second;
    std::optional<as::testing::MoveTracer> tracer{std::in_place, 5};
    const auto stats = tracer->stats();
    std::unique_ptr<int> pointer;
    int traced = 0;

    std::ignore = as::whenAll(context, first.future(), second.future())
                      .then(context, [&](std::tuple<std::unique_ptr<int>, as::testing::MoveTracer> values) {
                          pointer = std::move(std::get<0>(values));
                          traced = std::get<1>(values).value();
                      });
    first.fulfill(std::make_unique<int>(3));
    second.fulfill(std::move(*tracer));
    tracer.reset();
    processAll();

    ASSERT_NE(pointer, nullptr);
    EXPECT_EQ(*pointer, 3);
    EXPECT_EQ(traced, 5);
    EXPECT_EQ(stats.copies(), 0);
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-CM-002
TEST_F(WhenAllTest, Given_ReadyInputs_When_WhenAll_Then_NothingIsFulfilledBeforeProcessEventsAndItRunsOnTheContextThread)
{
    const as::Context context;
    bool ran = false;
    bool onThread = false;

    std::ignore = as::whenAll(context, as::Future<int>{1}, as::Future<void>{}).then(context, [&](const std::tuple<int, std::monostate>&) {
        ran = true;
        onThread = as::Executor::thisThread()->isThisThread();
    });
    EXPECT_FALSE(ran);
    processAll();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(onThread);
}

// AS-CM-003
TEST_F(WhenAllTest, Given_BrokenInputAndPendingInput_When_WhenAll_Then_ResultIsPendingUntilAllSettledThenBrokenAndReleased)
{
    const as::Context context;
    const as::testing::TestPromise<int> pending;
    std::optional<as::Promise<int>> broken{std::in_place};
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    bool ran = false;

    std::ignore = as::whenAll(context, broken->future(), pending.future())
                      .then(context, [&ran, tracer = std::move(*tracer)](const std::tuple<int, int>&) { ran = true; });
    tracer.reset();
    broken.reset();
    processAll();
    EXPECT_FALSE(stats.allDestroyed());

    pending.fulfill(1);
    processAll();

    EXPECT_FALSE(ran);
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-CM-003
TEST_F(WhenAllTest, Given_PendingInputs_When_ContextStops_Then_ResultIsBrokenAndDownstreamCaptureIsReleased)
{
    const as::testing::TestPromise<int> first;
    const as::testing::TestPromise<int> second;
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    {
        const as::Context context;
        std::ignore =
            as::whenAll(context, first.future(), second.future()).then(context, [tracer = std::move(*tracer)](const std::tuple<int, int>&) {
            });
        tracer.reset();
        first.fulfill(1);
        processAll();
        EXPECT_FALSE(stats.allDestroyed());
    }
    EXPECT_TRUE(stats.allDestroyed());
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
