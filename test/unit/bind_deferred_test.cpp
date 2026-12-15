// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/testing/fixture.h"

#include <gtest/gtest.h>

#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

namespace {

class BindDeferredTest : public as::testing::Test
{};

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CX-018
TEST_F(BindDeferredTest, Given_BoundCallable_When_Inspected_Then_TheWrapperReturnsVoid)
{
    const as::Context context;

    const auto wrapper = context.bindDeferred([](int value) { return value; });

    static_assert(std::is_void_v<decltype(wrapper(1))>);
    SUCCEED();
}

// AS-CX-018
TEST_F(BindDeferredTest, Given_CallOnTheContextThread_When_Called_Then_FRunsAfterTheCurrentTaskNotInsideTheCall)
{
    const as::Context context;
    std::vector<std::string> order;
    const auto wrapper = context.bindDeferred([&order] { order.emplace_back("f"); });
    context.post([&] {
        wrapper();
        order.emplace_back("after call");
    });

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(order, (std::vector<std::string>{"after call", "f"}));
}

// AS-CX-018
TEST_F(BindDeferredTest, Given_CallFromAnotherThread_When_Processed_Then_FRunsOnTheExecutor)
{
    const as::Context context;
    bool onExecutor = false;
    const auto wrapper = context.bindDeferred([&] { onExecutor = context.isThisThread(); });
    {
        const std::jthread caller{[&] { wrapper(); }};
    }
    EXPECT_FALSE(onExecutor);

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(onExecutor);
}

// AS-CX-018, AS-CX-031
TEST_F(BindDeferredTest, Given_Arguments_When_Called_Then_FReceivesStoredCopiesAsLvalues)
{
    const as::Context context;
    std::vector<std::string> seen;
    const auto wrapper = context.bindDeferred([&seen](std::string& text) {
        text += '!';
        seen.push_back(text);
    });
    {
        std::string text = "queued";
        wrapper(text);
        text = "changed";
        EXPECT_EQ(text, "changed");
    }

    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, (std::vector<std::string>{"queued!"}));
}

// AS-CX-019
TEST_F(BindDeferredTest, Given_ResetContext_When_WrapperIsCalled_Then_ItDoesNothing)
{
    as::Context context;
    bool ran = false;
    const auto wrapper = context.bindDeferred([&ran] { ran = true; });
    context.reset();

    wrapper();
    std::ignore = as::testing::processEvents();

    EXPECT_FALSE(ran);
}

// AS-CX-019
TEST_F(BindDeferredTest, Given_WrapperOutlivingTheContext_When_Called_Then_ItDoesNothing)
{
    auto context = std::make_unique<as::Context>();
    bool ran = false;
    const auto wrapper = context->bindDeferred([&ran] { ran = true; });
    context.reset();

    wrapper();
    std::ignore = as::testing::processEvents();

    EXPECT_FALSE(ran);
}

// AS-CX-015, AS-CX-019
TEST_F(BindDeferredTest, Given_QueuedCall_When_ContextIsReset_Then_CapturesAreReleasedAtOnceAndTheCallNeverRuns)
{
    as::Context context;
    bool ran = false;
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    const auto wrapper = context.bindDeferred([&ran, capture = std::move(capture)] { ran = true; });
    wrapper();
    EXPECT_FALSE(observed.expired());

    context.reset();

    EXPECT_TRUE(observed.expired());
    std::ignore = as::testing::processEvents();
    EXPECT_FALSE(ran);
}

// AS-CX-015, AS-CX-019
TEST_F(BindDeferredTest, Given_WrapperWithoutQueuedCalls_When_ContextIsDestroyed_Then_CapturesAreReleasedAtOnce)
{
    auto context = std::make_unique<as::Context>();
    auto capture = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = capture;
    const auto wrapper = context->bindDeferred([capture = std::move(capture)] {});
    EXPECT_FALSE(observed.expired());

    context.reset();

    EXPECT_TRUE(observed.expired());
}

// AS-CX-016, AS-CX-019
TEST_F(BindDeferredTest, Given_CopiesOfAWrapper_When_Called_Then_TheyShareOneCallableAndRunManyTimes)
{
    const as::Context context;
    std::vector<int> results;
    const auto first = context.bindDeferred([&results, count = 0]() mutable { results.push_back(++count); });
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy is the point of this test.
    const auto second = first;

    first();
    second();
    first();
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(results, (std::vector<int>{1, 2, 3}));
}

// AS-CX-017, AS-CX-019
TEST_F(BindDeferredTest, Given_QueuedCall_When_EveryWrapperCopyIsDestroyed_Then_TheCallStillRuns)
{
    const as::Context context;
    bool ran = false;
    {
        const auto wrapper = context.bindDeferred([&ran] { ran = true; });
        // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy is the point of this test.
        const auto copy = wrapper;
        copy();
    }
    EXPECT_FALSE(ran);

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
}

// AS-CX-030
TEST_F(BindDeferredTest, Given_ThrowingCallable_When_Processed_Then_TheExceptionReachesTheExecutorsHandler)
{
    const as::Context context;
    bool handled = false;
    as::Executor::thisThread()->setExceptionHandler([&handled](const std::exception_ptr&) { handled = true; });
    const auto wrapper = context.bindDeferred([] { throw std::runtime_error{"boom"}; });
    wrapper();

    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(handled);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
