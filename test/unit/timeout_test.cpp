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

#include <chrono>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

using namespace std::chrono_literals;

class TimeoutTest : public as::testing::Test
{};

void processAll()
{
    std::ignore = as::testing::processEvents();
}

template<typename F>
concept CanExpireIn = requires(as::Context& context, F future) { as::expiresIn(context, 1ms, std::move(future)); };

// AS-CM-009, AS-CM-016: the static_assert stays; the compile-fail test is in test/compile_fail.
static_assert(std::is_empty_v<as::Timeout>);
static_assert(CanExpireIn<as::Future<int>>);
static_assert(CanExpireIn<as::Future<void>>);
static_assert(!CanExpireIn<as::Future<as::Future<int>>>);
static_assert(std::is_same_v<decltype(as::makeTimeout(std::declval<const as::Context&>(), 1ms)), as::Future<as::Timeout>>);
static_assert(std::is_same_v<decltype(as::expiresIn(std::declval<const as::Context&>(), 1ms, std::declval<as::Future<void>>())),
                             as::Future<std::variant<std::monostate, as::Timeout>>>);

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CM-008
TEST_F(TimeoutTest, Given_Timeout_When_TimeAdvances_Then_ReadyExactlyAtTheDelay)
{
    const as::Context context;
    bool ready = false;

    std::ignore = as::makeTimeout(context, 100ms).then(context, [&ready](as::Timeout) { ready = true; });
    std::ignore = as::testing::processEvents(99ms);
    EXPECT_FALSE(ready);
    std::ignore = as::testing::processEvents(1ms);

    EXPECT_TRUE(ready);
}

// AS-CM-008
TEST_F(TimeoutTest, Given_NegativeDelay_When_MakeTimeout_Then_ReadyOnTheNextProcessEvents)
{
    const as::Context context;
    bool ready = false;

    std::ignore = as::makeTimeout(context, -5ms).then(context, [&ready](as::Timeout) { ready = true; });
    EXPECT_FALSE(ready);
    processAll();

    EXPECT_TRUE(ready);
}

// AS-CM-010
TEST_F(TimeoutTest, Given_PendingTimeout_When_ContextStops_Then_FutureIsBrokenAndCaptureReleased)
{
    std::optional<as::testing::MoveTracer> tracer{std::in_place};
    const auto stats = tracer->stats();
    bool ran = false;
    {
        const as::Context context;
        std::ignore = as::makeTimeout(context, 100ms).then(context, [&ran, tracer = std::move(*tracer)](as::Timeout) { ran = true; });
        tracer.reset();
        EXPECT_FALSE(stats.allDestroyed());
    }

    EXPECT_FALSE(ran);
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-CM-011
TEST_F(TimeoutTest, Given_InputFirst_When_ExpiresIn_Then_IndexZeroHoldsTheResult)
{
    const as::Context context;
    const as::testing::TestPromise<std::string> input;
    std::optional<std::size_t> index;
    std::string text;

    std::ignore = as::expiresIn(context, 100ms, input.future()).then(context, [&](std::variant<std::string, as::Timeout> value) {
        index = value.index();
        if (const auto* result = std::get_if<0>(&value)) {
            text = *result;
        }
    });
    input.fulfill("done");
    std::ignore = as::testing::processEvents(200ms);

    EXPECT_EQ(index, std::optional<std::size_t>{0});
    EXPECT_EQ(text, "done");
}

// AS-CM-011
TEST_F(TimeoutTest, Given_TimeoutFirst_When_ExpiresIn_Then_IndexOneAndLateInputIsIgnored)
{
    const as::Context context;
    const as::testing::TestPromise<int> input;
    std::optional<std::size_t> index;
    int calls = 0;

    std::ignore = as::expiresIn(context, 100ms, input.future()).then(context, [&](const std::variant<int, as::Timeout>& value) {
        index = value.index();
        ++calls;
    });
    std::ignore = as::testing::processEvents(100ms);
    input.fulfill(1);
    processAll();

    EXPECT_EQ(index, std::optional<std::size_t>{1});
    EXPECT_EQ(calls, 1);
}

// AS-CM-011
TEST_F(TimeoutTest, Given_VoidInput_When_ExpiresIn_Then_ItIsMonostate)
{
    const as::Context context;
    const as::testing::TestPromise<void> input;
    std::optional<std::size_t> index;

    std::ignore = as::expiresIn(context, 100ms, input.future()).then(context, [&](const std::variant<std::monostate, as::Timeout>& value) {
        index = value.index();
    });
    input.fulfill();
    processAll();

    EXPECT_EQ(index, std::optional<std::size_t>{0});
}

// AS-CM-011, AS-CM-017
TEST_F(TimeoutTest, Given_BrokenInput_When_ExpiresIn_Then_TheTimeoutIsYielded)
{
    const as::Context context;
    std::optional<as::Promise<int>> input{std::in_place};
    std::optional<std::size_t> index;

    std::ignore = as::expiresIn(context, 100ms, input->future()).then(context, [&](const std::variant<int, as::Timeout>& value) {
        index = value.index();
    });
    input.reset();
    processAll();
    EXPECT_FALSE(index.has_value());
    std::ignore = as::testing::processEvents(100ms);

    EXPECT_EQ(index, std::optional<std::size_t>{1});
}

// AS-CM-012
TEST_F(TimeoutTest, Given_ReadyInputs_When_WhenAllWithTimeout_Then_NotEarlierThanTheTimeout)
{
    const as::Context context;
    bool ready = false;

    std::ignore = as::whenAll(context, as::makeTimeout(context, 100ms), as::Future<int>{1})
                      .then(context, [&ready](const std::tuple<as::Timeout, int>&) { ready = true; });
    processAll();
    EXPECT_FALSE(ready);
    std::ignore = as::testing::processEvents(99ms);
    EXPECT_FALSE(ready);
    std::ignore = as::testing::processEvents(1ms);

    EXPECT_TRUE(ready);
}

// AS-CM-012
TEST_F(TimeoutTest, Given_PendingInput_When_WhenAnyWithTimeout_Then_NotLaterThanTheTimeout)
{
    const as::Context context;
    const as::testing::TestPromise<int> never;
    std::optional<std::size_t> index;

    std::ignore = as::whenAny(context, as::makeTimeout(context, 100ms), never.future())
                      .then(context, [&](const std::variant<as::Timeout, int>& value) { index = value.index(); });
    std::ignore = as::testing::processEvents(99ms);
    EXPECT_FALSE(index.has_value());
    std::ignore = as::testing::processEvents(1ms);

    EXPECT_EQ(index, std::optional<std::size_t>{0});
}

// AS-TM-033
TEST_F(TimeoutTest, Given_IgnoredTimeout_When_InputWon_Then_TimeoutStaysQueuedUntilDue)
{
    const as::Context context;
    const as::testing::TestPromise<int> input;
    int calls = 0;

    std::ignore = as::expiresIn(context, 100ms, input.future()).then(context, [&calls](const std::variant<int, as::Timeout>&) { ++calls; });
    input.fulfill(1);
    EXPECT_EQ(as::testing::processEvents(), 2U); // the input's continuation and the delivery of the result
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(as::testing::processEvents(99ms), 0U); // the timeout is still queued
    EXPECT_EQ(as::testing::processEvents(1ms), 2U);  // it runs when due, and its delivery is ignored
    EXPECT_EQ(calls, 1);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
