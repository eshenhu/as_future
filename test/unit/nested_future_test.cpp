// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"

#include <gtest/gtest.h>

#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

using as::detail::FutureAccess;

class NestedFutureTest : public as::testing::Test
{};

/** A capture whose release can be observed: capture() hands out the one owner, and the probe is released when it is gone. */
class Probe
{
public:
    [[nodiscard]] std::shared_ptr<int> capture()
    {
        auto owner = std::make_shared<int>(0);
        m_observer = owner;
        return owner;
    }

    [[nodiscard]] bool isReleased() const
    {
        return m_observer.expired();
    }

private:
    std::weak_ptr<int> m_observer;
};

void processAll()
{
    std::ignore = as::testing::processEvents();
}

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming)

// AS-FP-012
TEST_F(NestedFutureTest, Given_ContinuationReturningFuture_When_Then_Then_ResultIsFutureOfFuture)
{
    const as::Context context;
    const as::Promise<int> promise;

    const auto result = promise.future().then(context, [](int value) { return as::Future<int>{value}; });

    static_assert(std::is_same_v<std::remove_const_t<decltype(result)>, as::Future<as::Future<int>>>);
}

// AS-FP-017
TEST_F(NestedFutureTest, Given_InnerFuture_When_ConstructingNestedFuture_Then_ItIsReady)
{
    const as::Promise<int> inner;

    const as::Future<as::Future<int>> nested = inner.future();

    EXPECT_TRUE(FutureAccess::state(nested)->isReady());
}

// AS-FP-018
TEST_F(NestedFutureTest, Given_PendingInner_When_ThenOnNested_Then_ContinuationGetsValueOnceInnerIsReady)
{
    const as::Context context;
    const as::Promise<int> inner;
    const as::Future<as::Future<int>> nested = inner.future();
    int seen = 0;
    int calls = 0;
    std::ignore = nested.then(context, [&](int value) {
        ++calls;
        seen = value;
    });

    processAll();
    EXPECT_EQ(calls, 0);
    inner.fulfill(9);
    EXPECT_EQ(calls, 0);
    processAll();

    EXPECT_EQ(calls, 1);
    EXPECT_EQ(seen, 9);
}

// AS-FP-018
TEST_F(NestedFutureTest, Given_PendingOuter_When_InnerIsProvidedLate_Then_ContinuationRunsOnce)
{
    const as::Context context;
    const as::Promise<as::Future<int>> outer;
    const as::Promise<int> inner;
    int seen = 0;
    std::ignore = outer.future().then(context, [&seen](int value) { seen = value; });

    outer.fulfill(inner.future());
    inner.fulfill(4);
    processAll();

    EXPECT_EQ(seen, 4);
}

// AS-FP-018
TEST_F(NestedFutureTest, Given_NestedVoidFuture_When_Then_Then_ContinuationTakesNoArgument)
{
    const as::Context context;
    const as::Promise<void> inner;
    const as::Future<as::Future<void>> nested = inner.future();
    int calls = 0;
    std::ignore = nested.then(context, [&calls] { ++calls; });

    inner.fulfill();
    processAll();

    EXPECT_EQ(calls, 1);
}

// AS-FP-018
TEST_F(NestedFutureTest, Given_MoveOnlyInnerValue_When_ThenOnNested_Then_ValueIsMovedIn)
{
    const as::Context context;
    const as::Future<as::Future<std::unique_ptr<int>>> nested = as::Future<std::unique_ptr<int>>{std::make_unique<int>(3)};
    int seen = 0;
    std::ignore = nested.then(context, [&seen](std::unique_ptr<int> value) { seen = *value; });

    processAll();

    EXPECT_EQ(seen, 3);
}

// AS-FP-018, AS-FP-014
TEST_F(NestedFutureTest, Given_ThenReturningFuture_When_ChainedWithThen_Then_ContinuationGetsInnerValue)
{
    const as::Context context;
    const as::Promise<int> source;
    const as::Promise<int> inner;
    int seen = 0;
    std::ignore = source.future()
                      .then(context, [future = inner.future()](int) mutable { return std::move(future); })
                      .then(context, [&seen](int value) { seen = value; });

    source.fulfill(1);
    processAll();
    EXPECT_EQ(seen, 0);
    inner.fulfill(11);
    processAll();

    EXPECT_EQ(seen, 11);
}

// AS-FP-019
TEST_F(NestedFutureTest, Given_ReadyNested_When_Unwrap_Then_ResultIsReadyOnlyAfterTheContextHop)
{
    const as::Context context;
    const as::Future<as::Future<int>> nested = as::Future<int>{5};

    const as::Future<int> flat = nested.unwrap(context);

    EXPECT_FALSE(FutureAccess::state(flat)->isReady());
    processAll();
    ASSERT_TRUE(FutureAccess::state(flat)->isReady());
    EXPECT_EQ(FutureAccess::state(flat)->value(), 5);
}

// AS-FP-019
TEST_F(NestedFutureTest, Given_PendingInner_When_Unwrap_Then_ResultBecomesReadyWithTheInnerValue)
{
    const as::Context context;
    const as::Promise<int> inner;
    const as::Future<int> flat = as::Future<as::Future<int>>{inner.future()}.unwrap(context);

    processAll();
    EXPECT_FALSE(FutureAccess::state(flat)->isReady());
    inner.fulfill(8);
    processAll();

    ASSERT_TRUE(FutureAccess::state(flat)->isReady());
    EXPECT_EQ(FutureAccess::state(flat)->value(), 8);
}

// AS-FP-019
TEST_F(NestedFutureTest, Given_NestedVoid_When_Unwrap_Then_ResultIsReadyVoidFuture)
{
    const as::Context context;
    const as::Future<as::Future<void>> nested = as::Future<void>{};

    const as::Future<void> flat = nested.unwrap(context);

    processAll();
    EXPECT_TRUE(FutureAccess::state(flat)->isReady());
}

// AS-FP-012, AS-BK-002
TEST_F(NestedFutureTest, Given_BrokenInner_When_ThenOnNested_Then_CapturesAreReleasedAndResultIsBroken)
{
    const as::Context context;
    Probe probe;
    bool ran = false;
    std::unique_ptr<as::Promise<int>> inner = std::make_unique<as::Promise<int>>();
    const as::Future<as::Future<int>> nested = inner->future();

    const auto result = nested.then(context, [&ran, capture = probe.capture()](int) { ran = true; });
    EXPECT_FALSE(probe.isReleased());
    inner.reset();

    EXPECT_TRUE(probe.isReleased());
    EXPECT_TRUE(FutureAccess::state(result)->isBroken());
    processAll();
    EXPECT_FALSE(ran);
}

// AS-BK-002
TEST_F(NestedFutureTest, Given_BrokenOuter_When_ThenOnNested_Then_CapturesAreReleasedAndResultIsBroken)
{
    const as::Context context;
    Probe probe;
    auto outer = std::make_unique<as::Promise<as::Future<int>>>();
    const as::Future<as::Future<int>> nested = outer->future();

    const auto result = nested.then(context, [capture = probe.capture()](int) {});
    outer.reset();

    EXPECT_TRUE(probe.isReleased());
    EXPECT_TRUE(FutureAccess::state(result)->isBroken());
}

// AS-BK-002
TEST_F(NestedFutureTest, Given_BrokenInner_When_Unwrap_Then_ResultIsBroken)
{
    const as::Context context;
    auto inner = std::make_unique<as::Promise<int>>();
    const as::Future<as::Future<int>> nested = inner->future();

    const as::Future<int> flat = nested.unwrap(context);
    inner.reset();

    EXPECT_TRUE(FutureAccess::state(flat)->isBroken());
}

// AS-BK-003
TEST_F(NestedFutureTest, Given_NestedContinuationWaitingForInner_When_ContextStops_Then_CapturesAreReleased)
{
    auto context = std::make_unique<as::Context>();
    Probe probe;
    const as::Promise<int> inner;
    const as::Future<as::Future<int>> nested = inner.future();
    bool ran = false;
    std::ignore = nested.then(*context, [&ran, capture = probe.capture()](int) { ran = true; });

    context.reset();

    EXPECT_TRUE(probe.isReleased());
    inner.fulfill(1);
    processAll();
    EXPECT_FALSE(ran);
}

// NOLINTEND(readability-identifier-naming)

} // namespace
