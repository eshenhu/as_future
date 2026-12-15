// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/composition.h"
#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "as/testing/tracer.h"

#include <gtest/gtest.h>

#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

class ExecuteContextTest : public as::testing::Test
{};

void processAll()
{
    std::ignore = as::testing::processEvents();
}

constexpr auto addOne = [](int value) { return value + 1; };
constexpr auto noop = [] {};
constexpr auto asFuture = [](int value) { return as::Future<int>{value}; };

// AS-CM-013: result types follow then().
static_assert(std::is_same_v<decltype(as::execute(std::declval<const as::Context&>(), addOne, 1)), as::Future<int>>);
static_assert(std::is_same_v<decltype(as::execute(std::declval<const as::Context&>(), noop)), as::Future<void>>);
static_assert(std::is_same_v<decltype(as::execute(std::declval<const as::Context&>(), asFuture, 1)), as::Future<as::Future<int>>>);

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CM-013
TEST_F(ExecuteContextTest, Given_CallOnContextThread_When_Execute_Then_FunctionRunsOnlyAfterProcessEvents)
{
    const as::Context context;
    bool ran = false;
    std::optional<int> received;

    std::ignore = as::execute(
                      context,
                      [&ran](int value) {
                          ran = true;
                          return value * 2;
                      },
                      21)
                      .then(context, [&received](int result) { received = result; });
    EXPECT_FALSE(ran);
    processAll();

    EXPECT_TRUE(ran);
    EXPECT_EQ(received, std::optional<int>{42});
}

// AS-CM-013
TEST_F(ExecuteContextTest, Given_VoidFunction_When_Execute_Then_FutureVoidBecomesReady)
{
    const as::Context context;
    bool ran = false;
    bool ready = false;

    std::ignore = as::execute(context, [&ran] { ran = true; }).then(context, [&ready] { ready = true; });
    processAll();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(ready);
}

// AS-CM-013
TEST_F(ExecuteContextTest, Given_FunctionReturningFuture_When_Execute_Then_NestedFutureIsFlattenedByThen)
{
    const as::Context context;
    std::optional<int> received;

    std::ignore = as::execute(context, asFuture, 5).then(context, [&received](int value) { received = value; });
    processAll();

    EXPECT_EQ(received, std::optional<int>{5});
}

// AS-CM-013
TEST_F(ExecuteContextTest, Given_LvalueAndRvalueArguments_When_Execute_Then_ArgumentsAreCopiedOrMovedOnce)
{
    const as::Context context;
    const as::testing::CopyTracer lvalue;
    as::testing::CopyTracer rvalue;
    const auto lvalueStats = lvalue.stats();
    const auto rvalueStats = rvalue.stats();

    std::ignore = as::execute(context, [](const as::testing::CopyTracer&, const as::testing::CopyTracer&) {}, lvalue, std::move(rvalue));
    EXPECT_EQ(lvalueStats.copies(), 1);
    EXPECT_EQ(rvalueStats.copies(), 0);
    processAll();

    EXPECT_EQ(lvalueStats.copies(), 1);
    EXPECT_EQ(rvalueStats.copies(), 0);
}

// AS-CM-014
TEST_F(ExecuteContextTest, Given_ContextStops_When_TaskNotRunYet_Then_FunctionIsNotInvokedCapturesReleasedFutureBroken)
{
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    bool ran = false;
    bool continued = false;
    {
        const as::Context context;
        std::ignore =
            as::execute(context, [&ran, tracer = std::move(*tracer)] { ran = true; }).then(context, [&continued] { continued = true; });
        tracer.reset();
        EXPECT_FALSE(stats.allDestroyed());
    }

    EXPECT_FALSE(ran);
    EXPECT_FALSE(continued);
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-CM-014
TEST_F(ExecuteContextTest, Given_ContextReset_When_TaskNotRunYet_Then_FunctionIsNotInvokedAndCapturesReleased)
{
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    bool ran = false;
    as::Context context;

    std::ignore = as::execute(context, [&ran, tracer = std::move(*tracer)] { ran = true; });
    tracer.reset();
    context.reset();
    processAll();

    EXPECT_FALSE(ran);
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-CM-013, AS-BK-004
TEST_F(ExecuteContextTest, Given_ThrowingFunction_When_Execute_Then_FutureIsBrokenAndHandlerGetsTheException)
{
    const as::Context context;
    bool handled = false;
    bool continued = false;
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    as::Executor::thisThread()->setExceptionHandler([&handled](const std::exception_ptr&) { handled = true; });

    std::ignore = as::execute(context, [tracer = std::move(*tracer)]() -> int {
                      throw std::runtime_error{"boom"};
                  }).then(context, [&continued](int) { continued = true; });
    tracer.reset();
    processAll();

    EXPECT_TRUE(handled);
    EXPECT_FALSE(continued);
    EXPECT_TRUE(stats.allDestroyed());
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
