// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// The executor and timer conformance suites, instantiated for TestExecutor. The suites move time with a clock they inject, or
// with the real one, so TestExecutor runs here with a clock instead of its virtual one. The virtual clock is tested in
// process_events_test.cpp.

#include "as/testing/test_executor.h"
#include "executor_conformance.h"
#include "timer_suite.h"

#include <chrono>
#include <memory>
#include <utility>

namespace as::testing_support {

/// The executor suite checks real delays through run(), so it gets a real clock.
template<>
struct ExecutorConformanceTraits<as::testing::TestExecutor>
{
    static std::shared_ptr<Executor> make()
    {
        return std::make_shared<as::testing::TestExecutor>(SlowTaskLimits{}, [] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch());
        });
    }
};

} // namespace as::testing_support

namespace {

/// Creates a TestExecutor on every thread that asks, for the timer suite's Thread tests. The test runtime's own factory
/// refuses other threads (AS-RT-009).
class ClockedTestExecutorFactory final : public as::ExecutorFactory
{
public:
    ClockedTestExecutorFactory(as::SlowTaskLimits limits, as::testing::TestExecutor::Clock clock)
        : m_limits{limits}
        , m_clock{std::move(clock)}
    {}

    [[nodiscard]] std::shared_ptr<as::Executor> makeExecutor() override
    {
        return std::make_shared<as::testing::TestExecutor>(m_limits, m_clock);
    }

private:
    as::SlowTaskLimits m_limits;
    as::testing::TestExecutor::Clock m_clock;
};

struct TestExecutorTypes
{
    using ExecutorType = as::testing::TestExecutor;
    using FactoryType = ClockedTestExecutorFactory;
};

} // namespace

AS_INSTANTIATE_EXECUTOR_CONFORMANCE(TestExecutor, as::testing::TestExecutor);
AS_INSTANTIATE_TIMER_SUITE(TestExecutor, TestExecutorTypes);
