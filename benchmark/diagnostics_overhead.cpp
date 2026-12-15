// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// The cost of the slow-task checks. The same batch is
// posted and run twice in one process, first with both checks disabled and then with the defaults (2 seconds each), so both
// halves see the same machine and the same load. Posting and executing are measured together, because the checks do work in
// both.
//
//   bazel run --config=opt //benchmark:diagnostics_overhead -- --benchmark-samples 10

#include "as/event_loop.h"
#include "as/slow_task_limits.h"

#include <chrono>
#include <cstddef>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {

constexpr std::size_t kTasks = 1'000'000;

/** @brief Both checks off (AS-EX-019). */
constexpr as::SlowTaskLimits kChecksDisabled{
    .maxWaitInQueueTime = std::chrono::milliseconds{0},
    .maxTaskExecutionTime = std::chrono::milliseconds{0},
};

/** @brief Post @p count empty tasks, then a task that stops the loop, and run it. */
int postAndRun(as::EventLoop& loop, std::size_t count)
{
    for (std::size_t task = 0; task < count; ++task) {
        loop.post([] {});
    }
    loop.post([&loop] { loop.stop(); });
    return loop.run();
}

// The test case only groups the benchmarks.
// NOLINTBEGIN(readability-function-cognitive-complexity, misc-use-anonymous-namespace)

TEST_CASE("Post and run throughput with slow-task checks on and off", "[diagnostics]")
{
    BENCHMARK("1000000 tasks, checks disabled")
    {
        as::EventLoop loop{kChecksDisabled};
        return postAndRun(loop, kTasks);
    };

    BENCHMARK("1000000 tasks, checks enabled")
    {
        as::EventLoop loop;
        return postAndRun(loop, kTasks);
    };
}

// NOLINTEND(readability-function-cognitive-complexity, misc-use-anonymous-namespace)

} // namespace
