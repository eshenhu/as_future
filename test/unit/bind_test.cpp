// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/fixture.h"

#include <gtest/gtest.h>

#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <variant>
#include <vector>

namespace {

class BindTest : public as::testing::Test
{};

/**
 * @brief Record the value of @p future in @p seen, as soon as it is ready.
 *
 * map() runs inline, so @p seen is set before this returns when the future is already ready, and stays empty otherwise.
 */
template<typename T>
void observe(const as::Future<T>& future, std::optional<T>& seen)
{
    std::ignore = future.map([&seen](T value) noexcept { seen = std::move(value); });
}

/** @brief Whether the observed future was ready and held @c std::nullopt. */
template<typename T>
bool isReadyEmpty(const std::optional<std::optional<T>>& seen)
{
    return seen.has_value() && !seen->has_value();
}

/** @brief Whether the observed future was ready and held a value. */
template<typename T>
bool isReadyWithValue(const std::optional<std::optional<T>>& seen)
{
    return seen.has_value() && seen->has_value();
}

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CX-011
TEST_F(BindTest, Given_Callables_When_Bound_Then_TheWrapperReturnsAFutureOfOptional)
{
    const as::Context context;

    const auto plain = context.bind([](int value) { return value * 2; });
    const auto nothing = context.bind([] {});
    const auto flattened = context.bind([](int value) { return as::Future<int>{value}; });
    const auto flattenedVoid = context.bind([] { return as::Future<void>{}; });

    static_assert(std::is_same_v<decltype(plain(1)), as::Future<std::optional<int>>>);
    static_assert(std::is_same_v<decltype(nothing()), as::Future<std::optional<std::monostate>>>);
    static_assert(std::is_same_v<decltype(flattened(1)), as::Future<std::optional<int>>>);
    static_assert(std::is_same_v<decltype(flattenedVoid()), as::Future<std::optional<std::monostate>>>);
    SUCCEED();
}

// AS-CX-011, AS-CX-012
TEST_F(BindTest, Given_WrapperCalledOnTheExecutorThread_When_Called_Then_FRunsInsideTheCallAndTheFutureIsReady)
{
    const as::Context context;
    auto wrapper = context.bind([](int value) { return value * 2; });
    std::optional<std::optional<int>> seen;
    bool ranInsideCall = false;
    context.post([&] {
        const auto future = wrapper(21);
        observe(future, seen);
        ranInsideCall = seen.has_value();
    });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ranInsideCall);
    EXPECT_EQ(seen, std::optional<std::optional<int>>{std::optional<int>{42}});
}

// AS-CX-011, AS-CX-012
TEST_F(BindTest, Given_VoidCallable_When_CalledInline_Then_TheFutureHoldsAMonostate)
{
    const as::Context context;
    bool ran = false;
    auto wrapper = context.bind([&ran] { ran = true; });
    std::optional<std::optional<std::monostate>> seen;
    context.post([&] { observe(wrapper(), seen); });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(isReadyWithValue(seen));
}

// AS-CX-013
TEST_F(BindTest, Given_WrapperCalledOffTheExecutorThread_When_Called_Then_FIsPostedAndRunsOnTheExecutor)
{
    const as::Context context;
    bool onExecutor = false;
    const auto wrapper = context.bind([&](int value) {
        onExecutor = context.isThisThread();
        return value + 1;
    });
    std::optional<std::optional<int>> seen;

    observe(wrapper(1), seen);

    EXPECT_FALSE(seen.has_value());
    EXPECT_FALSE(onExecutor);
    std::ignore = as::testing::processEvents();
    EXPECT_TRUE(onExecutor);
    EXPECT_EQ(seen, std::optional<std::optional<int>>{std::optional<int>{2}});
}

// AS-CX-013
TEST_F(BindTest, Given_WrapperCalledFromAnotherThread_When_Processed_Then_FRunsOnTheExecutorWithTheResult)
{
    const as::Context context;
    bool onExecutor = false;
    auto wrapper = context.bind([&](int value) {
        onExecutor = context.isThisThread();
        return value;
    });
    std::optional<std::optional<int>> seen;
    {
        const std::jthread caller{[&] { observe(wrapper(5), seen); }};
    }

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(onExecutor);
    EXPECT_EQ(seen, std::optional<std::optional<int>>{std::optional<int>{5}});
}

// AS-CX-014
TEST_F(BindTest, Given_ResetContext_When_WrapperIsCalled_Then_FDoesNotRunAndTheFutureIsReadyWithNullopt)
{
    as::Context context;
    bool ran = false;
    const auto wrapper = context.bind([&ran](int) {
        ran = true;
        return 1;
    });
    context.reset();
    std::optional<std::optional<int>> seen;

    observe(wrapper(1), seen);

    EXPECT_TRUE(isReadyEmpty(seen));
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(ran);
}

// AS-CX-014
TEST_F(BindTest, Given_WrapperOutlivingTheContext_When_Called_Then_FutureIsReadyWithNullopt)
{
    auto context = std::make_unique<as::Context>();
    auto wrapper = context->bind([](int value) { return value; });
    context.reset();
    std::optional<std::optional<int>> seen;
    bool calledInsideTask = false;
    const as::Context other;
    other.post([&] {
        observe(wrapper(1), seen);
        calledInsideTask = true;
    });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(calledInsideTask);
    EXPECT_TRUE(isReadyEmpty(seen));
}

// AS-CX-015
TEST_F(BindTest, Given_QueuedCall_When_ContextIsReset_Then_CapturesAreReleasedAtOnceAndTheFutureIsReadyWithNullopt)
{
    as::Context context;
    bool ran = false;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    const auto wrapper = context.bind([&ran, capture = std::move(capture)](int) {
        ran = true;
        return 1;
    });
    std::optional<std::optional<int>> seen;
    observe(wrapper(1), seen);
    EXPECT_FALSE(observed.expired());

    context.reset();

    EXPECT_TRUE(observed.expired());
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(ran);
    EXPECT_TRUE(isReadyEmpty(seen));
}

// AS-CX-015
TEST_F(BindTest, Given_WrapperWithoutQueuedCalls_When_ContextIsDestroyed_Then_CapturesAreReleasedAtOnce)
{
    auto context = std::make_unique<as::Context>();
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    const auto wrapper = context->bind([capture = std::move(capture)] {});
    EXPECT_FALSE(observed.expired());

    context.reset();

    EXPECT_TRUE(observed.expired());
}

// AS-CX-016
TEST_F(BindTest, Given_CopiesOfAWrapper_When_Called_Then_TheyShareOneCallableAndRunManyTimes)
{
    const as::Context context;
    auto first = context.bind([count = 0]() mutable { return ++count; });
    auto second = first;
    std::vector<int> results;
    context.post([&] {
        for (const auto* wrapper : {&first, &second, &first}) {
            std::optional<std::optional<int>> seen;
            observe((*wrapper)(), seen);
            results.push_back(**seen);
        }
    });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(results, (std::vector<int>{1, 2, 3}));
}

// AS-CX-017
TEST_F(BindTest, Given_QueuedCall_When_EveryWrapperCopyIsDestroyed_Then_TheCallStillRuns)
{
    const as::Context context;
    bool ran = false;
    std::optional<std::optional<int>> seen;
    {
        const auto wrapper = context.bind([&ran] {
            ran = true;
            return 7;
        });
        // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy is the point of this test.
        const auto copy = wrapper;
        observe(copy(), seen);
    }
    EXPECT_FALSE(ran);

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
    EXPECT_EQ(seen, std::optional<std::optional<int>>{std::optional<int>{7}});
}

// AS-CX-011
TEST_F(BindTest, Given_CallableReturningAFuture_When_CalledInline_Then_TheResultIsFlattenedAndReadyWithTheInnerValue)
{
    const as::Context context;
    auto wrapper = context.bind([](int value) { return as::Future<int>{value}; });
    std::optional<std::optional<int>> seen;
    context.post([&] { observe(wrapper(9), seen); });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, std::optional<std::optional<int>>{std::optional<int>{9}});
}

// AS-CX-011
TEST_F(BindTest, Given_CallableReturningAPendingFuture_When_Posted_Then_TheResultBecomesReadyWhenTheInnerOneDoes)
{
    const as::Context context;
    as::Promise<int> inner;
    const auto wrapper = context.bind([&inner] { return inner.future(); });
    std::optional<std::optional<int>> seen;

    observe(wrapper(), seen);
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(seen.has_value());
    inner.fulfill(4);

    EXPECT_EQ(seen, std::optional<std::optional<int>>{std::optional<int>{4}});
}

// AS-CX-011
TEST_F(BindTest, Given_CallableReturningAVoidFuture_When_Called_Then_TheResultHoldsAMonostate)
{
    const as::Context context;
    const auto wrapper = context.bind([] { return as::Future<void>{}; });
    std::optional<std::optional<std::monostate>> seen;

    observe(wrapper(), seen);
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(isReadyWithValue(seen));
}

// AS-CX-011
TEST_F(BindTest, Given_InnerFutureThatBreaks_When_Called_Then_TheResultIsBroken)
{
    const as::Context context;
    auto inner = std::make_unique<as::Promise<int>>();
    const auto wrapper = context.bind([future = inner->future()] { return future; });
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = wrapper().map([capture = std::move(capture)](std::optional<int>) noexcept {});
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(observed.expired());

    inner.reset();

    EXPECT_TRUE(observed.expired());
}

// AS-CX-030
TEST_F(BindTest, Given_ThrowingCallable_When_CalledInline_Then_TheExceptionReachesTheCaller)
{
    const as::Context context;
    auto wrapper = context.bind([]() -> int { throw std::runtime_error{"boom"}; });
    bool caught = false;
    context.post([&] {
        try {
            std::ignore = wrapper();
        } catch (const std::runtime_error&) {
            caught = true;
        }
    });

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(caught);
}

// AS-CX-030
TEST_F(BindTest, Given_ThrowingCallable_When_Posted_Then_ItReachesTheExceptionHandlerAndTheFutureIsBroken)
{
    const as::Context context;
    bool handled = false;
    as::Executor::thisThread()->setExceptionHandler([&handled](const std::exception_ptr&) { handled = true; });
    const auto wrapper = context.bind([]() -> int { throw std::runtime_error{"boom"}; });
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    std::ignore = wrapper().map([capture = std::move(capture)](std::optional<int>) noexcept {});

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(handled);
    EXPECT_TRUE(observed.expired());
}

// AS-CX-031
TEST_F(BindTest, Given_GenericLambda_When_Called_Then_ItAcceptsDifferentArguments)
{
    const as::Context context;
    const auto wrapper = context.bind([](const auto& left, const auto& right) { return left + right; });
    std::optional<std::optional<int>> asInt;
    std::optional<std::optional<double>> asDouble;

    observe(wrapper(1, 2), asInt);
    observe(wrapper(1.5, 2.0), asDouble);
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(asInt, std::optional<std::optional<int>>{std::optional<int>{3}});
    EXPECT_EQ(asDouble, std::optional<std::optional<double>>{std::optional<double>{3.5}});
}

// AS-CX-031
TEST_F(BindTest, Given_LvalueReferenceParameter_When_CalledInlineOrPosted_Then_InlineSeesTheCallersObjectAndPostedACopy)
{
    const as::Context context;
    auto wrapper = context.bind([](int& value) { value += 1; });
    int posted = 5;
    int inlined = 5;

    std::ignore = wrapper(posted);
    context.post([&] { std::ignore = wrapper(inlined); });
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(posted, 5);
    EXPECT_EQ(inlined, 6);
}

// AS-CX-031
TEST_F(BindTest, Given_PostedCall_When_ArgumentsAreDestroyedBeforeItRuns_Then_FStillSeesTheStoredCopies)
{
    const as::Context context;
    std::vector<std::string> seen;
    const auto wrapper = context.bind([&seen](const std::string& text) { seen.push_back(text); });
    {
        std::string text = "queued";
        std::ignore = wrapper(text);
        text = "changed";
    }

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, (std::vector<std::string>{"queued"}));
}

// The inline path re-enters user code from the caller's stack (plan section 9, risk list).
// AS-CX-012
TEST_F(BindTest, Given_CallableThatCallsItsOwnWrapper_When_CalledInline_Then_ItRunsNestedBeforeTheOuterCallReturns)
{
    const as::Context context;
    std::vector<int> order;
    std::function<void(int)> self;
    const auto wrapper = context.bind([&](int depth) {
        order.push_back(depth);
        if (depth > 0) {
            self(depth - 1);
        }
        order.push_back(-depth);
    });
    self = [wrapper](int depth) { std::ignore = wrapper(depth); };
    context.post([&] { self(2); });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(order, (std::vector<int>{2, 1, 0, 0, -1, -2}));
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
