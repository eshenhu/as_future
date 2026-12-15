// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/expected.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <csignal>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

using as::detail::FutureAccess;

struct Code
{
    int value;

    friend bool operator==(Code, Code) = default;
};

class WhenOkTest : public as::testing::Test
{};

class WhenOkDeathTest : public as::testing::Test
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
concept CanWhenOk = requires(const Future& future, const as::Context& context, F f) { future.whenOk(context, std::move(f)); };

void processAll()
{
    std::ignore = as::testing::processEvents();
}

// AS-WO-001, AS-WO-004, AS-WO-007: the static_assert stays; the compile-fail tests are in test/compile_fail.
using IntFuture = as::FutureExpected<int, Code>;
constexpr auto toExpected = [](int value) { return as::Expected<int, Code>{value + 1}; };
constexpr auto toFuture = [](int value) { return as::FutureExpected<int, Code>{value + 1}; };
constexpr auto toPlainInt = [](int value) { return value; };
constexpr auto toOtherError = [](int value) { return as::Expected<int, std::string>{value}; };
static_assert(CanWhenOk<IntFuture, decltype(toExpected)>);
static_assert(CanWhenOk<IntFuture, decltype(toFuture)>);
static_assert(!CanWhenOk<IntFuture, decltype(toPlainInt)>);
static_assert(!CanWhenOk<IntFuture, decltype(toOtherError)>);
static_assert(!CanWhenOk<as::Future<int>, decltype(toExpected)>);
static_assert(!CanWhenOk<as::Future<void>, decltype([] { return as::Expected<int, Code>{}; })>);
static_assert(CanWhenOk<as::Future<IntFuture>, decltype(toExpected)>);
static_assert(!CanWhenOk<as::Future<as::Future<int>>, decltype(toExpected)>);
static_assert(std::is_same_v<as::FutureExpected<int>, as::Future<as::Expected<int, as::Failure>>>);
static_assert(std::is_same_v<as::PromisedExpected<int, Code>, as::Promise<as::Expected<int, Code>>>);

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-WO-001
TEST_F(WhenOkTest, Given_PlainValue_When_ConvertedToFutureExpected_Then_ItIsReadyAndHoldsTheValue)
{
    const as::FutureExpected<int> future = 42;

    ASSERT_TRUE(FutureAccess::state(future)->isReady());
    EXPECT_EQ(FutureAccess::state(future)->value(), 42);
}

// AS-WO-001
TEST_F(WhenOkTest, Given_Unexpected_When_ConvertedToFutureExpected_Then_ItIsReadyAndHoldsTheError)
{
    const as::FutureExpected<int, Code> future = as::Unexpected{Code{3}};

    ASSERT_TRUE(FutureAccess::state(future)->isReady());
    EXPECT_EQ(FutureAccess::state(future)->value().error(), Code{3});
}

// AS-WO-002
TEST_F(WhenOkTest, Given_Value_When_WhenOk_Then_ContinuationGetsTheValueAndResultHoldsItsOutcome)
{
    const as::Context context;
    const as::PromisedExpected<int, Code> promise;
    const auto result = promise.future().whenOk(context, [](int value) { return as::Expected<std::string, Code>{std::to_string(value)}; });

    promise.fulfill(7);
    processAll();

    ASSERT_TRUE(FutureAccess::state(result)->isReady());
    EXPECT_EQ(FutureAccess::state(result)->value().value(), "7");
}

// AS-WO-002
TEST_F(WhenOkTest, Given_VoidValue_When_WhenOk_Then_ContinuationTakesNoArgument)
{
    const as::Context context;
    const as::PromisedExpected<void, Code> promise;
    int calls = 0;
    const auto result = promise.future().whenOk(context, [&calls] {
        ++calls;
        return as::Expected<void, Code>{};
    });

    promise.fulfill(as::Expected<void, Code>{});
    processAll();

    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(FutureAccess::state(result)->value().has_value());
}

// AS-WO-003
TEST_F(WhenOkTest, Given_Error_When_WhenOk_Then_ContinuationIsSkippedAndTheErrorIsForwardedUnchanged)
{
    const as::Context context;
    const as::PromisedExpected<int, Code> promise;
    bool ran = false;
    const auto result = promise.future().whenOk(context, [&ran](int value) {
        ran = true;
        return as::Expected<std::string, Code>{std::to_string(value)};
    });

    promise.fulfill(as::Unexpected{Code{5}});
    processAll();

    EXPECT_FALSE(ran);
    ASSERT_TRUE(FutureAccess::state(result)->isReady());
    EXPECT_EQ(FutureAccess::state(result)->value().error(), Code{5});
}

// AS-WO-003
TEST_F(WhenOkTest, Given_VoidError_When_WhenOk_Then_TheErrorIsForwarded)
{
    const as::Context context;
    const as::FutureExpected<void, Code> source = as::Unexpected{Code{8}};
    const auto result = source.whenOk(context, [] { return as::Expected<void, Code>{}; });

    processAll();

    EXPECT_EQ(FutureAccess::state(result)->value().error(), Code{8});
}

// AS-WO-005
TEST_F(WhenOkTest, Given_ContinuationReturningFuture_When_WhenOk_Then_ResultIsFutureOfFutureAndErrorsAreReadyFutures)
{
    const as::Context context;
    const as::PromisedExpected<int, Code> inner;
    const as::FutureExpected<int, Code> okSource = 1;
    const as::FutureExpected<int, Code> errorSource = as::Unexpected{Code{2}};

    const auto okResult = okSource.whenOk(context, [future = inner.future()](int) mutable { return std::move(future); });
    const auto errorResult = errorSource.whenOk(context, [](int) { return as::FutureExpected<int, Code>{0}; });

    static_assert(std::is_same_v<std::remove_const_t<decltype(okResult)>, as::Future<as::FutureExpected<int, Code>>>);
    processAll();
    ASSERT_TRUE(FutureAccess::state(errorResult)->isReady());
    EXPECT_EQ(FutureAccess::state(FutureAccess::state(errorResult)->value())->value().error(), Code{2});
    EXPECT_FALSE(FutureAccess::state(okResult)->isReady() && FutureAccess::state(FutureAccess::state(okResult)->value())->isReady());
}

// AS-WO-005, AS-FP-019
TEST_F(WhenOkTest, Given_ContinuationReturningFuture_When_Unwrapped_Then_InnerOutcomeArrives)
{
    const as::Context context;
    const as::PromisedExpected<int, Code> inner;
    const as::FutureExpected<int, Code> source = 1;
    const as::FutureExpected<int, Code> flat =
        source.whenOk(context, [future = inner.future()](int) mutable { return std::move(future); }).unwrap(context);

    inner.fulfill(10);
    processAll();

    ASSERT_TRUE(FutureAccess::state(flat)->isReady());
    EXPECT_EQ(FutureAccess::state(flat)->value().value(), 10);
}

// AS-WO-006
TEST_F(WhenOkTest, Given_NestedFutureOfExpected_When_WhenOk_Then_InnerIsAwaitedFirst)
{
    const as::Context context;
    const as::PromisedExpected<int, Code> inner;
    const as::Future<as::FutureExpected<int, Code>> nested = inner.future();
    int seen = 0;
    const auto result = nested.whenOk(context, [&seen](int value) {
        seen = value;
        return as::Expected<int, Code>{value * 2};
    });

    processAll();
    EXPECT_EQ(seen, 0);
    inner.fulfill(4);
    processAll();

    EXPECT_EQ(seen, 4);
    EXPECT_EQ(FutureAccess::state(result)->value().value(), 8);
}

// AS-WO-006, AS-WO-003
TEST_F(WhenOkTest, Given_NestedFutureWithError_When_WhenOk_Then_TheErrorIsForwarded)
{
    const as::Context context;
    const as::Future<as::FutureExpected<int, Code>> nested = as::FutureExpected<int, Code>{as::Unexpected{Code{6}}};
    bool ran = false;
    const auto result = nested.whenOk(context, [&ran](int value) {
        ran = true;
        return as::Expected<int, Code>{value};
    });

    processAll();

    EXPECT_FALSE(ran);
    EXPECT_EQ(FutureAccess::state(result)->value().error(), Code{6});
}

// AS-WO-008
TEST_F(WhenOkTest, Given_ReadyFuture_When_WhenOk_Then_ContinuationNeverRunsInline)
{
    const as::Context context;
    const as::FutureExpected<int> source = 1;
    bool ran = false;
    std::ignore = source.whenOk(context, [&ran](int value) {
        ran = true;
        return as::Expected<int>{value};
    });

    EXPECT_FALSE(ran);
    processAll();
    EXPECT_TRUE(ran);
}

// AS-WO-008
TEST_F(WhenOkDeathTest, Given_FutureWithContinuation_When_WhenOkIsCalledAgain_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Context context;
            const as::FutureExpected<int> source = 1;
            std::ignore = source.whenOk(context, [](int value) { return as::Expected<int>{value}; });
            std::ignore = source.whenOk(context, [](int value) { return as::Expected<int>{value}; });
        },
        ::testing::KilledBySignal(SIGABRT), "only one continuation");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
