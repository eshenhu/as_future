// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/event_loop.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <chrono>
#include <csignal>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

namespace {

class ContextTest : public as::testing::Test
{};

class ContextDeathTest : public as::testing::Test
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

struct NotCallable
{};

template<typename C>
concept HasStopToken = requires(const C& context) { context.stopToken(); };

template<typename C>
concept HasIsEmpty = requires(const C& context) { context.isEmpty(); };

template<typename F>
concept CanCallBound = requires(const as::Context& context, F f) { context.bind(std::move(f))(); };

template<typename F>
concept CanCallBoundDeferred = requires(const as::Context& context, F f) { context.bindDeferred(std::move(f))(); };

enum class Origin : std::uint8_t
{
    Post,
    PostDelayed,
    BindInline,
    BindPosted,
    BindDeferred,
    Then,
    OnStop,
};

/** @brief Stop a context from inside one of its own callables of kind @p origin, by reset() or by destroying it. */
void stopFromOwnCallable(Origin origin, bool destroy)
{
    auto context = std::make_unique<as::Context>();
    const as::Context other;
    const auto stop = [&] {
        if (destroy) {
            context.reset();
        } else {
            context->reset();
        }
    };
    const as::Promise<int> promise;
    switch (origin) {
    case Origin::Post:
        context->post(stop);
        break;
    case Origin::PostDelayed:
        context->post(as::Executor::Delay{0}, stop);
        break;
    case Origin::BindInline:
        other.post([wrapper = context->bind(stop)] { std::ignore = wrapper(); });
        break;
    case Origin::BindPosted:
        std::ignore = context->bind(stop)();
        break;
    case Origin::BindDeferred:
        context->bindDeferred(stop)();
        break;
    case Origin::Then:
        std::ignore = promise.future().then(*context, [stop](int) { stop(); });
        promise.fulfill(1);
        break;
    case Origin::OnStop:
        context->onStop(stop);
        context->reset();
        break;
    }
    std::ignore = as::testing::processEvents();
}

/** @brief Stop a context from another thread while its executor runs a task. */
void stopOffThreadWhileRunning(bool destroy)
{
    auto context = std::make_unique<as::Context>();
    context->post([&] {
        std::thread worker{[&] {
            if (destroy) {
                context.reset();
            } else {
                context->reset();
            }
        }};
        worker.join();
    });
    std::ignore = as::testing::processEvents();
}

struct OriginCase
{
    Origin origin;
    bool destroy;
};

class ContextOwnCallableDeathTest : public ContextDeathTest, public ::testing::WithParamInterface<OriginCase>
{};

// TEST_F declares classes named after the Given_When_Then test name, and EXPECT_EXIT expands to deep branches.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CX-001, AS-CX-004
TEST_F(ContextTest, Given_NoExecutor_When_ContextIsConstructed_Then_ItBindsToTheCallingThreadsExecutor)
{
    const as::Context context;

    EXPECT_EQ(context.executor(), as::Executor::thisThread());
}

// AS-CX-001, AS-CX-004
TEST_F(ContextTest, Given_HeldExecutor_When_ContextIsConstructed_Then_ItBindsToThatExecutor)
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context context{loop};

    EXPECT_EQ(context.executor(), loop);
}

// AS-CX-001
TEST_F(ContextDeathTest, Given_NullExecutor_When_ContextIsConstructed_Then_ProcessAborts)
{
    EXPECT_EXIT(std::ignore = as::Context{std::shared_ptr<as::Executor>{}}, ::testing::KilledBySignal(SIGABRT), "null executor");
}

// AS-CX-002
TEST_F(ContextTest, Given_ContextType_When_Inspected_Then_ItIsNeitherCopyableNorMovable)
{
    static_assert(!std::is_copy_constructible_v<as::Context>);
    static_assert(!std::is_move_constructible_v<as::Context>);
    static_assert(!std::is_copy_assignable_v<as::Context>);
    static_assert(!std::is_move_assignable_v<as::Context>);
    SUCCEED();
}

// AS-CX-004
TEST_F(ContextTest, Given_Context_When_CheckingIsThisThread_Then_ItFollowsTheExecutor)
{
    const as::Context context;
    bool insideTask = false;
    EXPECT_FALSE(context.isThisThread());
    context.post([&] { insideTask = context.isThisThread(); });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(insideTask);
    EXPECT_FALSE(context.isThisThread());
}

// AS-CX-006
TEST_F(ContextTest, Given_PostedTask_When_PostReturns_Then_TheTaskHasNotRun)
{
    const as::Context context;
    bool ran = false;

    context.post([&ran] { ran = true; });

    EXPECT_FALSE(ran);
    std::ignore = as::testing::processEvents();
    EXPECT_TRUE(ran);
}

// AS-CX-006
TEST_F(ContextTest, Given_SeveralTasks_When_ProcessEvents_Then_TheyRunInPostOrder)
{
    const as::Context context;
    std::vector<int> order;
    context.post([&order] { order.push_back(1); });
    context.post([&order] { order.push_back(2); });
    context.post([&order] { order.push_back(3); });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

// AS-CX-006
TEST_F(ContextTest, Given_MoveOnlyCapture_When_Posted_Then_TheTaskRunsWithIt)
{
    const as::Context context;
    int seen = 0;
    context.post([&seen, owned = std::make_unique<int>(7)] { seen = *owned; });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, 7);
}

// AS-CX-006
TEST_F(ContextTest, Given_TaskThatPosts_When_ProcessEvents_Then_TheNewTaskRunsAfterTheCurrentOne)
{
    const as::Context context;
    std::vector<int> order;
    context.post([&] {
        context.post([&order] { order.push_back(2); });
        order.push_back(1);
    });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(order, (std::vector<int>{1, 2}));
}

// AS-CX-003, AS-CX-007
TEST_F(ContextTest, Given_QueuedTask_When_ContextIsDestroyed_Then_TheTaskNeverRunsAndItsCapturesAreReleasedAtOnce)
{
    auto context = std::make_unique<as::Context>();
    bool ran = false;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    context->post([&ran, capture = std::move(capture)] { ran = true; });
    EXPECT_FALSE(observed.expired());

    context.reset();

    EXPECT_TRUE(observed.expired());
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(ran);
}

// AS-CX-007
TEST_F(ContextTest, Given_TwoContexts_When_OneIsDestroyed_Then_TheOthersTasksStillRun)
{
    auto stopped = std::make_unique<as::Context>();
    const as::Context alive;
    int stoppedRuns = 0;
    int aliveRuns = 0;
    stopped->post([&stoppedRuns] { ++stoppedRuns; });
    alive.post([&aliveRuns] { ++aliveRuns; });
    stopped.reset();

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(stoppedRuns, 0);
    EXPECT_EQ(aliveRuns, 1);
}

// AS-CX-003
TEST_F(ContextTest, Given_TaskThatAlreadyRan_When_ContextIsDestroyed_Then_ItsCapturesWereReleasedAfterTheRun)
{
    auto context = std::make_unique<as::Context>();
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    context->post([capture = std::move(capture)] {});

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(observed.expired());
}

// AS-CX-007
TEST_F(ContextTest, Given_ContextBoundToAnotherExecutor_When_Polled_Then_TheTaskRunsThere)
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context context{loop};
    bool onLoop = false;
    context.post([&] { onLoop = loop->isThisThread(); });

    EXPECT_FALSE(onLoop);
    EXPECT_TRUE(loop->poll());

    EXPECT_TRUE(onLoop);
}

// AS-CX-008
TEST_F(ContextTest, Given_DelayedTask_When_TimeAdvances_Then_ItRunsOnlyAtItsDueTime)
{
    const as::Context context;
    bool ran = false;
    context.post(std::chrono::milliseconds{10}, [&ran] { ran = true; });

    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(ran);
    std::ignore = as::testing::processEvents(std::chrono::milliseconds{9});
    EXPECT_FALSE(ran);
    std::ignore = as::testing::processEvents(std::chrono::milliseconds{1});

    EXPECT_TRUE(ran);
}

// AS-CX-008
TEST_F(ContextTest, Given_NegativeDelay_When_Posted_Then_TheTaskIsDueAtOnce)
{
    const as::Context context;
    bool ran = false;
    context.post(std::chrono::milliseconds{-5}, [&ran] { ran = true; });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
}

// AS-CX-008
TEST_F(ContextTest, Given_DelayedTask_When_ContextIsDestroyedBeforeDueTime_Then_CapturesAreReleasedAtOnceAndTheTaskNeverRuns)
{
    auto context = std::make_unique<as::Context>();
    bool ran = false;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    context->post(std::chrono::milliseconds{10}, [&ran, capture = std::move(capture)] { ran = true; });

    context.reset();

    EXPECT_TRUE(observed.expired());
    std::ignore = as::testing::processEvents(std::chrono::milliseconds{20});
    EXPECT_FALSE(ran);
}

// AS-CX-009
TEST_F(ContextTest, Given_PendingTasks_When_Reset_Then_TheyNeverRunButTasksPostedAfterwardsDo)
{
    as::Context context;
    std::vector<int> order;
    context.post([&order] { order.push_back(1); });
    context.post(std::chrono::milliseconds{5}, [&order] { order.push_back(2); });

    context.reset();
    context.post([&order] { order.push_back(3); });
    std::ignore = as::testing::processEvents(std::chrono::milliseconds{10});

    EXPECT_EQ(order, (std::vector<int>{3}));
}

// AS-CX-009
TEST_F(ContextTest, Given_PendingContinuation_When_Reset_Then_ItNeverRunsAndItsCapturesAreReleasedAtOnce)
{
    as::Context context;
    const as::Promise<int> promise;
    bool ran = false;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = promise.future().then(context, [&ran, capture = std::move(capture)](int) { ran = true; });

    context.reset();

    EXPECT_TRUE(observed.expired());
    promise.fulfill(1);
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(ran);
}

// AS-CX-009
TEST_F(ContextTest, Given_ResetContext_When_ContinuationIsAttachedAfterwards_Then_ItRunsNormally)
{
    as::Context context;
    context.reset();
    bool ran = false;

    std::ignore = as::Future<int>{1}.then(context, [&ran](int) { ran = true; });
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
    EXPECT_EQ(context.executor(), as::Executor::thisThread());
}

// AS-CX-027
TEST_F(ContextTest, Given_CaptureThatPostsWhenReleased_When_Reset_Then_ThatTaskBelongsToTheNewGenerationAndRuns)
{
    as::Context context;
    bool ran = false;
    std::shared_ptr<void> poster{nullptr, [&](void*) { context.post([&ran] { ran = true; }); }};
    context.post([poster = std::move(poster)] {});

    context.reset();
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
}

// AS-CX-028
TEST_F(ContextTest, Given_QueuedTask_When_ResetOffThreadWhileExecutorIdle_Then_CapturesDieOnThatThreadBeforeResetReturns)
{
    const auto loop = std::make_shared<as::EventLoop>();
    as::Context context{loop};
    std::thread::id destroyedOn;
    std::shared_ptr<void> sentinel{nullptr, [&destroyedOn](void*) { destroyedOn = std::this_thread::get_id(); }};
    context.post([sentinel = std::move(sentinel)] {});
    std::thread::id resetter;
    std::jthread worker{[&] {
        resetter = std::this_thread::get_id();
        context.reset();
    }};
    worker.join();

    EXPECT_NE(destroyedOn, std::thread::id{});
    EXPECT_EQ(destroyedOn, resetter);
}

// AS-CX-028
TEST_F(ContextTest, Given_QueuedTask_When_ContextDestroyedOffThreadWhileExecutorIdle_Then_CapturesDieOnThatThread)
{
    const auto loop = std::make_shared<as::EventLoop>();
    auto context = std::make_unique<as::Context>(loop);
    std::thread::id destroyedOn;
    std::shared_ptr<void> sentinel{nullptr, [&destroyedOn](void*) { destroyedOn = std::this_thread::get_id(); }};
    context->post([sentinel = std::move(sentinel)] {});
    std::thread::id destroyer;
    std::jthread worker{[&] {
        destroyer = std::this_thread::get_id();
        context.reset();
    }};
    worker.join();

    EXPECT_NE(destroyedOn, std::thread::id{});
    EXPECT_EQ(destroyedOn, destroyer);
}

// AS-CX-020
TEST_F(ContextTest, Given_OnStopHandler_When_Reset_Then_ItRunsOnceOnTheCallingThreadAndNotAgain)
{
    as::Context context;
    int runs = 0;
    std::thread::id ranOn;
    context.onStop([&] {
        ++runs;
        ranOn = std::this_thread::get_id();
    });
    EXPECT_EQ(runs, 0);

    context.reset();
    context.reset();

    EXPECT_EQ(runs, 1);
    EXPECT_EQ(ranOn, std::this_thread::get_id());
}

// AS-CX-020
TEST_F(ContextTest, Given_OnStopHandler_When_ContextIsDestroyed_Then_ItRunsOnce)
{
    int runs = 0;
    {
        as::Context context;
        context.onStop([&runs] { ++runs; });
        EXPECT_EQ(runs, 0);
    }

    EXPECT_EQ(runs, 1);
}

// AS-CX-020
TEST_F(ContextTest, Given_SeveralHandlers_When_Reset_Then_TheyRunInRegistrationOrder)
{
    as::Context context;
    std::vector<int> order;
    context.onStop([&order] { order.push_back(1); });
    context.onStop([&order] { order.push_back(2); });
    context.onStop([&order] { order.push_back(3); });

    context.reset();

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

// AS-CX-020, AS-CX-028
TEST_F(ContextTest, Given_OnStopHandler_When_Reset_Then_ItsCapturesAreReleasedAtOnce)
{
    as::Context context;
    bool released = false;
    std::shared_ptr<void> sentinel{nullptr, [&released](void*) { released = true; }};
    context.onStop([sentinel = std::move(sentinel)] {});
    EXPECT_FALSE(released);

    context.reset();

    EXPECT_TRUE(released);
}

// AS-CX-020
TEST_F(ContextTest, Given_HandlerRegisteredAfterReset_When_ResetAgain_Then_ItBelongsToTheNewGeneration)
{
    as::Context context;
    context.reset();
    int runs = 0;
    context.onStop([&runs] { ++runs; });
    EXPECT_EQ(runs, 0);

    context.reset();

    EXPECT_EQ(runs, 1);
}

// AS-CX-027
TEST_F(ContextTest, Given_HandlerThatPosts_When_Reset_Then_TheTaskRunsInTheNewGeneration)
{
    as::Context context;
    bool ran = false;
    context.onStop([&] { context.post([&ran] { ran = true; }); });

    context.reset();
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
}

// AS-CX-027
TEST_F(ContextTest, Given_HandlerThatRegistersAnotherHandler_When_ResetTwice_Then_TheSecondRunsOnTheSecondReset)
{
    as::Context context;
    int innerRuns = 0;
    context.onStop([&] { context.onStop([&innerRuns] { ++innerRuns; }); });

    context.reset();
    EXPECT_EQ(innerRuns, 0);
    context.reset();

    EXPECT_EQ(innerRuns, 1);
}

// AS-CX-025
TEST_F(ContextDeathTest, Given_ExecutorRunning_When_ResetOffThread_Then_ProcessAborts)
{
    EXPECT_EXIT(stopOffThreadWhileRunning(false), ::testing::KilledBySignal(SIGABRT), "off the executor thread");
}

// AS-CX-025
TEST_F(ContextDeathTest, Given_ExecutorRunning_When_ContextDestroyedOffThread_Then_ProcessAborts)
{
    EXPECT_EXIT(stopOffThreadWhileRunning(true), ::testing::KilledBySignal(SIGABRT), "off the executor thread");
}

// AS-CX-025
TEST_F(ContextTest, Given_ExecutorNotRunning_When_ResetAndDestroyedInline_Then_NothingAborts)
{
    auto context = std::make_unique<as::Context>();

    context->reset();
    context.reset();

    SUCCEED();
}

// AS-CX-026
TEST_P(ContextOwnCallableDeathTest, Given_OwnCallable_When_ItStopsItsContext_Then_ProcessAborts)
{
    const OriginCase param = GetParam();

    EXPECT_EXIT(stopFromOwnCallable(param.origin, param.destroy), ::testing::KilledBySignal(SIGABRT), "callable of the same context");
}

INSTANTIATE_TEST_SUITE_P(Origins, ContextOwnCallableDeathTest,
                         ::testing::Values(OriginCase{Origin::Post, false}, OriginCase{Origin::Post, true},
                                           OriginCase{Origin::PostDelayed, false}, OriginCase{Origin::PostDelayed, true},
                                           OriginCase{Origin::BindInline, false}, OriginCase{Origin::BindInline, true},
                                           OriginCase{Origin::BindPosted, false}, OriginCase{Origin::BindPosted, true},
                                           OriginCase{Origin::BindDeferred, false}, OriginCase{Origin::BindDeferred, true},
                                           OriginCase{Origin::Then, false}, OriginCase{Origin::Then, true},
                                           OriginCase{Origin::OnStop, false}, OriginCase{Origin::OnStop, true}));

// AS-CX-026
TEST_F(ContextTest, Given_CallableOfAnotherContext_When_ItResetsOrDestroysThisOne_Then_ItIsAllowed)
{
    const as::Context caller;
    as::Context reset;
    auto destroyed = std::make_unique<as::Context>();
    bool ran = false;
    caller.post([&] {
        reset.reset();
        destroyed.reset();
        ran = true;
    });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
}

// AS-CX-026
TEST_F(ContextTest, Given_ThrowingTask_When_ContextIsResetAfterwards_Then_TheCounterIsBalancedAndNothingAborts)
{
    as::Context context;
    as::Executor::thisThread()->setExceptionHandler([](const std::exception_ptr&) {});
    context.post([] { throw std::runtime_error{"boom"}; });
    std::ignore = as::testing::processEvents();

    context.reset();

    SUCCEED();
}

// AS-CX-026
TEST_F(ContextTest, Given_ThrowingInlineBind_When_ContextIsResetAfterwards_Then_TheCounterIsBalancedAndNothingAborts)
{
    as::Context context;
    const auto wrapper = context.bind([]() -> int { throw std::runtime_error{"boom"}; });
    bool caught = false;
    context.post([&] {
        try {
            std::ignore = wrapper();
        } catch (const std::runtime_error&) {
            caught = true;
        }
    });
    std::ignore = as::testing::processEvents();

    context.reset();

    EXPECT_TRUE(caught);
}

// AS-CX-022, AS-BK-005
TEST_F(ContextTest, Given_RunningContinuation_When_ItResetsAnotherContext_Then_ItCompletesAndFulfillsItsOutput)
{
    const as::Context first;
    as::Context second;
    const as::Promise<int> promise;
    std::optional<int> seen;
    std::ignore = promise.future()
                      .then(first,
                            [&second](int value) {
                                second.reset();
                                return value + 1;
                            })
                      .map([&seen](int value) noexcept { seen = value; });

    promise.fulfill(1);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, 2);
}

// AS-BK-015
TEST_F(ContextTest, Given_DownstreamContinuationOfAnotherContext_When_UpstreamContextIsReset_Then_ItIsReleasedWhenItsExecutorRuns)
{
    as::Context first;
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context second{loop};
    const as::Promise<int> promise;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = promise.future().then(first, [](int value) { return value; }).then(second, [capture = std::move(capture)](int) {});

    first.reset();

    EXPECT_FALSE(observed.expired());
    std::ignore = loop->poll();
    EXPECT_TRUE(observed.expired());
}

// AS-BK-015
TEST_F(ContextTest, Given_DownstreamWhenOkOfAnotherContext_When_UpstreamContextIsReset_Then_ItIsReleasedWhenItsExecutorRuns)
{
    using Outcome = as::Expected<int, int>;
    as::Context first;
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context second{loop};
    const as::Promise<Outcome> promise;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore =
        promise.future().then(first, [](Outcome value) { return value; }).whenOk(second, [capture = std::move(capture)](int value) {
            return Outcome{value};
        });

    first.reset();

    EXPECT_FALSE(observed.expired());
    std::ignore = loop->poll();
    EXPECT_TRUE(observed.expired());
}

// AS-BK-015
TEST_F(ContextTest, Given_NestedFutureOfAnotherContext_When_OuterPromiseDies_Then_ItIsReleasedWhenItsExecutorRuns)
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context second{loop};
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    {
        const as::Promise<as::Future<int>> outer;
        std::ignore = outer.future().then(second, [capture = std::move(capture)](int) {});
    }

    EXPECT_FALSE(observed.expired());
    std::ignore = loop->poll();
    EXPECT_TRUE(observed.expired());
}

// AS-BK-015
TEST_F(ContextTest, Given_NestedFutureOfAnotherContext_When_InnerPromiseDies_Then_ItIsReleasedWhenItsExecutorRuns)
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context second{loop};
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    const as::Promise<as::Future<int>> outer;
    std::optional<as::Promise<int>> inner{as::Promise<int>{}};
    std::ignore = outer.future().then(second, [capture = std::move(capture)](int) {});
    outer.fulfill(inner->future());

    inner.reset();

    EXPECT_FALSE(observed.expired());
    std::ignore = loop->poll();
    EXPECT_TRUE(observed.expired());
}

// AS-BK-015
TEST_F(ContextTest, Given_DownstreamContinuationOfAnotherContext_When_LastPromiseDies_Then_ItIsReleasedWhenItsExecutorRuns)
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context second{loop};
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    {
        const as::Promise<int> promise;
        std::ignore = promise.future().then(second, [capture = std::move(capture)](int) {});
    }

    EXPECT_FALSE(observed.expired());
    std::ignore = loop->poll();
    EXPECT_TRUE(observed.expired());
}

// AS-BK-015
TEST_F(ContextTest, Given_DownstreamContinuationOfTheSameContext_When_ContextIsReset_Then_ItIsReleasedInline)
{
    as::Context context;
    const as::Promise<int> promise;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = promise.future().then(context, [](int value) { return value; }).then(context, [capture = std::move(capture)](int) {});

    context.reset();

    EXPECT_TRUE(observed.expired());
}

// AS-BK-015
TEST_F(ContextTest, Given_TwoContextsOnTheSameExecutor_When_UpstreamIsResetOnThatThread_Then_DownstreamIsReleasedInline)
{
    as::Context first;
    const as::Context second;
    const as::Promise<int> promise;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = promise.future().then(first, [](int value) { return value; }).then(second, [capture = std::move(capture)](int) {});
    bool releasedInsideTask = false;
    const as::Context other;
    other.post([&] {
        first.reset();
        releasedInsideTask = observed.expired();
    });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(releasedInsideTask);
}

// AS-BK-016
TEST_F(ContextTest, Given_MapContinuation_When_ChainBreaks_Then_ItsCapturesDieOnTheBreakingThread)
{
    as::Context first;
    const as::Promise<int> promise;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = promise.future().then(first, [](int value) { return value; }).map([capture = std::move(capture)](int) noexcept {});

    first.reset();

    EXPECT_TRUE(observed.expired());
}

// ADR-0009
TEST_F(ContextTest, Given_UnrunTask_When_ExecutorIsDestroyed_Then_ItsCapturesAreReleased)
{
    auto loop = std::make_shared<as::EventLoop>();
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    loop->post([capture = std::move(capture)] {});
    EXPECT_FALSE(observed.expired());

    loop.reset();

    EXPECT_TRUE(observed.expired());
}

// AS-CX-024
TEST_F(ContextTest, Given_ContextType_When_Inspected_Then_RemovedMembersAndBindingsDoNotExist)
{
    static_assert(!HasStopToken<as::Context>);
    static_assert(!HasIsEmpty<as::Context>);
    static_assert(!CanCallBound<NotCallable>);
    static_assert(!CanCallBoundDeferred<NotCallable>);
    static_assert(CanCallBound<int (*)()>);
    SUCCEED();
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
