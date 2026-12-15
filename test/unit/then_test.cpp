// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <csignal>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using as::detail::FutureAccess;

class ThenTest : public as::testing::Test
{};

class ThenDeathTest : public as::testing::Test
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

template<typename Future, typename F>
concept CanThen = requires(const Future& future, const as::Context& context, F f) { future.then(context, std::move(f)); };

void processAll()
{
    std::ignore = as::testing::processEvents();
}

// TEST_F declares classes named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-FP-007, AS-FP-008, AS-FP-009
TEST_F(ThenTest, Given_PendingFuture_When_ThenThenFulfill_Then_ContinuationRunsOnceOnProcessEvents)
{
    const as::Context context;
    const as::Promise<int> promise;
    int calls = 0;
    int seen = 0;
    std::ignore = promise.future().then(context, [&](int value) {
        ++calls;
        seen = value;
        return 0;
    });

    promise.fulfill(7);

    EXPECT_EQ(calls, 0);
    processAll();
    processAll();
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(seen, 7);
}

// AS-FP-008, AS-FP-009, AS-FP-016
TEST_F(ThenTest, Given_ReadyFuture_When_Then_Then_ContinuationIsNotRunInline)
{
    const as::Context context;
    const as::Future<int> ready = 42;
    int seen = 0;

    std::ignore = ready.then(context, [&seen](int value) { seen = value; });

    EXPECT_EQ(seen, 0);
    processAll();
    EXPECT_EQ(seen, 42);
}

// AS-FP-007, AS-FP-012
TEST_F(ThenTest, Given_Continuation_When_Then_Then_TheResultTypeFollowsTheCallable)
{
    static_assert(std::is_same_v<decltype(std::declval<as::Future<int>>().then(std::declval<as::Context&>(), [](int) { return 1.5; })),
                                 as::Future<double>>);
    static_assert(
        std::is_same_v<decltype(std::declval<as::Future<int>>().then(std::declval<as::Context&>(), [](int) {})), as::Future<void>>);
    static_assert(
        std::is_same_v<decltype(std::declval<as::Future<void>>().then(std::declval<as::Context&>(), [] { return 1; })), as::Future<int>>);
    static_assert(std::is_same_v<decltype(std::declval<as::Future<int>>().then(std::declval<as::Context&>(),
                                                                               [](int) { return as::Future<std::string>{"x"}; })),
                                 as::Future<as::Future<std::string>>>);
    SUCCEED();
}

// AS-FP-007, AS-FP-012
TEST_F(ThenTest, Given_VoidFuture_When_Then_Then_ContinuationTakesNoArgument)
{
    const as::Context context;
    const as::Promise<void> promise;
    bool ran = false;
    std::ignore = promise.future().then(context, [&ran] { ran = true; });

    promise.fulfill();
    processAll();

    EXPECT_TRUE(ran);
}

// AS-FP-010
TEST_F(ThenTest, Given_WrongArity_When_CheckingThen_Then_ItDoesNotCompile)
{
    static_assert(CanThen<as::Future<int>, void (*)(int)>);
    static_assert(CanThen<as::Future<int>, void (*)(const int&)>);
    static_assert(CanThen<as::Future<int>, void (*)(int&&)>);
    static_assert(!CanThen<as::Future<int>, void (*)()>);
    static_assert(!CanThen<as::Future<int>, void (*)(int, int)>);
    static_assert(!CanThen<as::Future<int>, void (*)(std::string)>);
    static_assert(CanThen<as::Future<void>, void (*)()>);
    static_assert(!CanThen<as::Future<void>, void (*)(int)>);
    SUCCEED();
}

// AS-FP-011
TEST_F(ThenTest, Given_MoveOnlyValue_When_Then_Then_ItIsMovedIntoTheContinuation)
{
    const as::Context context;
    const as::Promise<std::unique_ptr<int>> promise;
    int seen = 0;
    std::ignore = promise.future().then(context, [&seen](std::unique_ptr<int> value) { seen = *value; });

    promise.fulfill(std::make_unique<int>(9));
    processAll();

    EXPECT_EQ(seen, 9);
}

// AS-FP-014
TEST_F(ThenTest, Given_Chain_When_Fulfilled_Then_EachStepGetsTheResultOfThePreviousOne)
{
    const as::Context context;
    const as::Promise<int> promise;
    std::vector<std::string> log;
    std::ignore = promise.future()
                      .then(context,
                            [&log](int value) {
                                log.emplace_back("first");
                                return value + 1;
                            })
                      .then(context,
                            [&log](int value) {
                                log.emplace_back("second");
                                return std::to_string(value);
                            })
                      .then(context, [&log](const std::string& value) { log.push_back(value); });

    promise.fulfill(1);
    processAll();

    EXPECT_EQ(log, (std::vector<std::string>{"first", "second", "2"}));
}

// AS-FP-015
TEST_F(ThenTest, Given_TwoFuturesOfOneContext_When_FulfilledInOrder_Then_ContinuationsRunInThatOrder)
{
    const as::Context context;
    const as::Promise<int> first;
    const as::Promise<int> second;
    std::vector<int> order;
    std::ignore = first.future().then(context, [&order](int) { order.push_back(1); });
    std::ignore = second.future().then(context, [&order](int) { order.push_back(2); });

    second.fulfill(0);
    first.fulfill(0);
    processAll();

    EXPECT_EQ(order, (std::vector<int>{2, 1}));
}

// AS-FP-007
TEST_F(ThenTest, Given_Continuation_When_Run_Then_ItRunsOnTheExecutorThreadOfTheContext)
{
    const as::Context context;
    const as::Promise<int> promise;
    bool onExecutor = false;
    std::ignore = promise.future().then(context, [&](int) { onExecutor = context.executor()->isThisThread(); });

    promise.fulfill(1);
    processAll();

    EXPECT_TRUE(onExecutor);
}

// AS-FP-028
TEST_F(ThenTest, Given_Continuation_When_EveryFutureHandleDies_Then_ItStillRuns)
{
    const as::Context context;
    const as::Promise<int> promise;
    int seen = 0;
    {
        const auto future = promise.future();
        std::ignore = future.then(context, [&seen](int value) { seen = value; });
    }

    promise.fulfill(3);
    processAll();

    EXPECT_EQ(seen, 3);
}

// AS-FP-026
TEST_F(ThenTest, Given_ContinuationHoldingItsSource_When_ItRuns_Then_TheLastHandleDiesWithoutDeadlock)
{
    const as::Context context;
    std::optional<as::Promise<int>> promise{std::in_place};
    auto source = promise->future();
    const std::weak_ptr<as::detail::SharedState<int>> weakState = FutureAccess::state(source);
    bool ran = false;
    std::ignore = source.then(context, [&ran, held = as::Future<int>{source}](int) { ran = true; });
    source = 0;
    promise->fulfill(1);
    promise.reset();

    processAll();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(weakState.expired());
}

// AS-BK-001
TEST_F(ThenTest, Given_PendingContinuation_When_LastPromiseDies_Then_ItIsReleasedAndNeverRuns)
{
    const as::Context context;
    Probe probe;
    bool ran = false;
    std::optional<as::Promise<int>> promise{std::in_place};
    std::ignore = promise->future().then(context, [&ran, capture = probe.capture()](int) { ran = true; });

    EXPECT_FALSE(probe.isReleased());
    promise.reset();

    EXPECT_TRUE(probe.isReleased());
    processAll();
    EXPECT_FALSE(ran);
}

// AS-BK-002
TEST_F(ThenTest, Given_Chain_When_TheFirstPromiseDies_Then_EveryStageIsReleasedAndNoneRuns)
{
    const as::Context context;
    Probe probeOne;
    Probe probeTwo;
    int calls = 0;
    std::optional<as::Promise<int>> promise{std::in_place};
    std::ignore = promise->future()
                      .then(context,
                            [&calls, capture = probeOne.capture()](int value) {
                                ++calls;
                                return value;
                            })
                      .then(context, [&calls, capture = probeTwo.capture()](int) { ++calls; });

    promise.reset();

    EXPECT_TRUE(probeOne.isReleased());
    EXPECT_TRUE(probeTwo.isReleased());
    processAll();
    EXPECT_EQ(calls, 0);
}

// AS-BK-003
TEST_F(ThenTest, Given_PendingContinuation_When_ContextStops_Then_CapturesAreReleasedAtTheStop)
{
    auto context = std::make_unique<as::Context>();
    Probe probe;
    const as::Promise<int> promise;
    bool ran = false;
    std::ignore = promise.future().then(*context, [&ran, capture = probe.capture()](int) { ran = true; });

    context.reset();

    EXPECT_TRUE(probe.isReleased());
    promise.fulfill(1);
    processAll();
    EXPECT_FALSE(ran);
}

// AS-BK-003
TEST_F(ThenTest, Given_QueuedContinuation_When_ContextStops_Then_CapturesAreReleasedAtTheStopAndItNeverRuns)
{
    auto context = std::make_unique<as::Context>();
    Probe probe;
    const as::Promise<int> promise;
    bool ran = false;
    std::ignore = promise.future().then(*context, [&ran, capture = probe.capture()](int) { ran = true; });
    promise.fulfill(1);

    context.reset();

    EXPECT_TRUE(probe.isReleased());
    processAll();
    EXPECT_FALSE(ran);
}

// AS-BK-003, AS-BK-002
TEST_F(ThenTest, Given_ContinuationOfStoppedContext_When_Stopped_Then_DownstreamIsBroken)
{
    auto stopped = std::make_unique<as::Context>();
    const as::Context alive;
    Probe downstreamProbe;
    const as::Promise<int> promise;
    bool ran = false;
    std::ignore =
        promise.future().then(*stopped, [](int value) { return value; }).then(alive, [&ran, capture = downstreamProbe.capture()](int) {
            ran = true;
        });

    stopped.reset();

    EXPECT_TRUE(downstreamProbe.isReleased());
    promise.fulfill(1);
    processAll();
    EXPECT_FALSE(ran);
}

// AS-BK-004
TEST_F(ThenTest, Given_ThrowingContinuation_When_Run_Then_DownstreamIsBrokenAndTheHandlerGetsTheException)
{
    const as::Context context;
    std::vector<std::string> handled;
    as::Executor::thisThread()->setExceptionHandler([&handled](const std::exception_ptr& error) {
        try {
            std::rethrow_exception(error);
        } catch (const std::runtime_error& e) {
            handled.emplace_back(e.what());
        }
    });
    Probe downstreamProbe;
    bool downstreamRan = false;
    const as::Promise<int> promise;
    std::ignore = promise.future()
                      .then(context, [](int) -> int { throw std::runtime_error{"boom"}; })
                      .then(context, [&downstreamRan, capture = downstreamProbe.capture()](int) { downstreamRan = true; });

    promise.fulfill(1);
    processAll();

    EXPECT_EQ(handled, (std::vector<std::string>{"boom"}));
    EXPECT_TRUE(downstreamProbe.isReleased());
    EXPECT_FALSE(downstreamRan);
}

// AS-BK-006
TEST_F(ThenTest, Given_ValueDelivered_When_SourceIsDestroyed_Then_TheContinuationStillRuns)
{
    const as::Context context;
    int seen = 0;
    {
        const as::Promise<int> promise;
        std::ignore = promise.future().then(context, [&seen](int value) { seen = value; });
        promise.fulfill(5);
    }

    processAll();

    EXPECT_EQ(seen, 5);
}

// AS-BK-007
TEST_F(ThenTest, Given_BrokenState_When_Then_Then_CallableIsReleasedAtOnceAndNeverRuns)
{
    const as::Context context;
    Probe probe;
    bool ran = false;
    std::optional<as::Future<int>> future;
    {
        const as::Promise<int> promise;
        future = promise.future();
    }

    std::ignore = future->then(context, [&ran, capture = probe.capture()](int) { ran = true; });

    EXPECT_TRUE(probe.isReleased());
    processAll();
    EXPECT_FALSE(ran);
}

// AS-BK-007, AS-BK-002
TEST_F(ThenTest, Given_BrokenState_When_Then_Then_TheReturnedFutureIsBroken)
{
    const as::Context context;
    std::optional<as::Future<int>> future;
    {
        const as::Promise<int> promise;
        future = promise.future();
    }

    const auto result = future->then(context, [](int value) { return value; });

    EXPECT_TRUE(FutureAccess::state(result)->isBroken());
}

// AS-FP-013
TEST_F(ThenDeathTest, Given_FutureWithContinuation_When_ThenIsCalledAgain_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Context context;
            const as::Promise<int> promise;
            const auto future = promise.future();
            std::ignore = future.then(context, [](int) {});
            std::ignore = future.then(context, [](int) {});
        },
        ::testing::KilledBySignal(SIGABRT), "only one continuation");
}

// AS-FP-024
TEST_F(ThenDeathTest, Given_MovedFromFuture_When_Then_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const as::Context context;
            as::Future<int> future = 1;
            const as::Future<int> moved = std::move(future);
            std::ignore = future.then(context, [](int) {}); // NOLINT(bugprone-use-after-move): the point of the test.
        },
        ::testing::KilledBySignal(SIGABRT), "moved from");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
