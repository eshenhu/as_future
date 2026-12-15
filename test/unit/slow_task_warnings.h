// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/task_runner.h"
#include "as/executor.h"
#include "as/log/log.h"
#include "as/slow_task_limits.h"
#include "recording_sink.h"

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <vector>

/// The slow-task warning suite (`docs/spec.md`, AS-EX-019), for every executor that measures slow tasks with the shared
/// task runner. Each executor instantiates it once, in its own test binary, with a type that names the executor and its
/// factory:
///
///     struct EventLoopTypes
///     {
///         using ExecutorType = as::EventLoop;
///         using FactoryType = as::EventLoopFactory;
///     };
///     AS_INSTANTIATE_SLOW_TASK_WARNINGS(EventLoop, EventLoopTypes);
///
/// Both types take `(SlowTaskLimits, detail::TaskRunner::Clock)` constructor arguments.
namespace as::testing_support {

/// Injectable clock: tests advance it; no sleep.
class FakeClock
{
public:
    void set(std::chrono::milliseconds now) noexcept
    {
        m_now = now;
    }

    void advance(std::chrono::milliseconds delta) noexcept
    {
        m_now += delta;
    }

    [[nodiscard]] std::chrono::milliseconds operator()() const noexcept
    {
        return m_now;
    }

private:
    std::chrono::milliseconds m_now{0};
};

template<typename Types>
class SlowTaskWarningsTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_sink = std::make_shared<RecordingSink>();
        as::log::setSink(m_sink);
        as::log::libraryContext().setLevel(as::log::Level::Warn);
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
    }

    [[nodiscard]] std::unique_ptr<Executor> makeExecutor(SlowTaskLimits limits)
    {
        return std::make_unique<typename Types::ExecutorType>(limits, fakeClock());
    }

    [[nodiscard]] std::unique_ptr<typename Types::FactoryType> makeFactory(SlowTaskLimits limits)
    {
        return std::make_unique<typename Types::FactoryType>(limits, fakeClock());
    }

    [[nodiscard]] std::vector<LoggedMessage> messages() const
    {
        return m_sink->messages();
    }

    FakeClock& clock() noexcept
    {
        return m_clock;
    }

private:
    [[nodiscard]] detail::TaskRunner::Clock fakeClock()
    {
        return [this] { return m_clock(); };
    }

    FakeClock m_clock;
    std::shared_ptr<RecordingSink> m_sink;
};

TYPED_TEST_SUITE_P(SlowTaskWarningsTest);

using namespace std::chrono_literals;

// TYPED_TEST_P declares a class named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming)

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_ImmediateTaskWaitingLongerThanLimit_When_Polled_Then_QueueWaitIsWarnedUnderAsft)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    executor->post([] {});
    this->clock().set(101ms);

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_ImmediateTaskWaitingAtLimit_When_Polled_Then_NoQueueWaitWarning)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    executor->post([] {});
    this->clock().set(100ms);

    EXPECT_TRUE(executor->poll());

    EXPECT_FALSE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_ZeroQueueWaitLimit_When_ImmediateTaskWaitsLong_Then_NoWarning)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 0ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    executor->post([] {});
    this->clock().set(10s);

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(this->messages().empty());
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_DelayedTask_When_WaitPastDueExceedsLimit_Then_QueueWaitCountsFromDueTime)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    // Due at 1s. From post time that is already >> 100ms; from due time the wait is only 101ms when polled at 1101ms.
    executor->post(1s, [] {});
    this->clock().set(1101ms);

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_DelayedTask_When_PolledJustAfterDueWithinLimit_Then_NoQueueWaitWarning)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 100ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    executor->post(1s, [] {});
    // 1s after post, but only 0ms after due — must not warn (would if wait counted from post).
    this->clock().set(1s);

    EXPECT_TRUE(executor->poll());

    EXPECT_FALSE(hasWarnContaining(this->messages(), "Event queue congested"));
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_TaskRunningLongerThanLimit_When_Polled_Then_ExecutionIsWarnedUnderAsft)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 0ms, .maxTaskExecutionTime = 50ms});
    this->clock().set(0ms);
    executor->post([this] { this->clock().advance(51ms); });

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(hasWarnContaining(this->messages(), "Event handling stalled"));
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_TaskRunningAtLimit_When_Polled_Then_NoExecutionWarning)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 0ms, .maxTaskExecutionTime = 50ms});
    this->clock().set(0ms);
    executor->post([this] { this->clock().advance(50ms); });

    EXPECT_TRUE(executor->poll());

    EXPECT_FALSE(hasWarnContaining(this->messages(), "Event handling stalled"));
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_ZeroExecutionLimit_When_TaskRunsLong_Then_NoWarning)
{
    const auto executor = this->makeExecutor({.maxWaitInQueueTime = 0ms, .maxTaskExecutionTime = 0ms});
    this->clock().set(0ms);
    executor->post([this] { this->clock().advance(10s); });

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(this->messages().empty());
}

// AS-EX-019
TYPED_TEST_P(SlowTaskWarningsTest, Given_FactoryWithCustomLimits_When_CreatedExecutorExceedsThem_Then_ItWarns)
{
    const auto factory = this->makeFactory({.maxWaitInQueueTime = 20ms, .maxTaskExecutionTime = 0ms});
    const auto executor = factory->makeExecutor();
    ASSERT_NE(executor, nullptr);
    this->clock().set(0ms);
    executor->post([] {});
    this->clock().set(21ms);

    EXPECT_TRUE(executor->poll());

    EXPECT_TRUE(hasWarnContaining(this->messages(), "Event queue congested"));
}

REGISTER_TYPED_TEST_SUITE_P(SlowTaskWarningsTest, Given_ImmediateTaskWaitingLongerThanLimit_When_Polled_Then_QueueWaitIsWarnedUnderAsft,
                            Given_ImmediateTaskWaitingAtLimit_When_Polled_Then_NoQueueWaitWarning,
                            Given_ZeroQueueWaitLimit_When_ImmediateTaskWaitsLong_Then_NoWarning,
                            Given_DelayedTask_When_WaitPastDueExceedsLimit_Then_QueueWaitCountsFromDueTime,
                            Given_DelayedTask_When_PolledJustAfterDueWithinLimit_Then_NoQueueWaitWarning,
                            Given_TaskRunningLongerThanLimit_When_Polled_Then_ExecutionIsWarnedUnderAsft,
                            Given_TaskRunningAtLimit_When_Polled_Then_NoExecutionWarning,
                            Given_ZeroExecutionLimit_When_TaskRunsLong_Then_NoWarning,
                            Given_FactoryWithCustomLimits_When_CreatedExecutorExceedsThem_Then_ItWarns);

// NOLINTEND(readability-identifier-naming)

} // namespace as::testing_support

/// Instantiates the slow-task suite for `Types`, with `Prefix` in the test names. Use it at namespace scope.
#define AS_INSTANTIATE_SLOW_TASK_WARNINGS(Prefix, Types)                                                                                   \
    namespace as::testing_support {                                                                                                        \
    INSTANTIATE_TYPED_TEST_SUITE_P(Prefix, SlowTaskWarningsTest, Types);                                                                   \
    }                                                                                                                                      \
    static_assert(true, "require a semicolon")
