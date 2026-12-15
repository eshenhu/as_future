// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// Post-and-run throughput of the executors: post N
// empty tasks, then run until the last one has run. The slow-task checks are disabled, so the numbers are about the queue.
//
//   bazel run --config=opt //benchmark:executor_throughput -- --benchmark-samples 10
//
// Add `"[eventloop]"` or `"[asio]"` to select one executor, and `"[immediate]"` or `"[delayed]"` to select the kind of task.

#include "as/adapters/asio_executor.h"
#include "as/event_loop.h"
#include "as/slow_task_limits.h"

#include <chrono>
#include <cstddef>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {

constexpr std::size_t kSmallBatch = 100'000;
constexpr std::size_t kLargeBatch = 1'000'000;

/** @brief The delay of a delayed task: due almost at once, so the run is not dominated by waiting. */
constexpr std::chrono::milliseconds kDelay{1};

/** @brief Both checks off: no wait-in-queue and no execution-time measurement against a limit (AS-EX-019). */
constexpr as::SlowTaskLimits kNoSlowTaskChecks{
    .maxWaitInQueueTime = std::chrono::milliseconds{0},
    .maxTaskExecutionTime = std::chrono::milliseconds{0},
};

/** @brief Post @p count empty tasks, then a task that stops the executor, and run it. Returns the exit code of run(). */
template<typename ExecutorType>
int postAndRun(std::size_t count, std::chrono::milliseconds delay)
{
    ExecutorType executor{kNoSlowTaskChecks};
    for (std::size_t task = 0; task < count; ++task) {
        if (delay.count() == 0) {
            executor.post([] {});
        } else {
            executor.post(delay, [] {});
        }
    }
    if (delay.count() == 0) {
        executor.post([&executor] { executor.stop(); });
    } else {
        executor.post(delay, [&executor] { executor.stop(); });
    }
    return executor.run();
}

// The test cases only group the benchmarks, and select them by tag.
// NOLINTBEGIN(readability-function-cognitive-complexity, misc-use-anonymous-namespace)

TEST_CASE("EventLoop posts and runs immediate tasks", "[eventloop][immediate]")
{
    BENCHMARK("100000 tasks")
    {
        return postAndRun<as::EventLoop>(kSmallBatch, std::chrono::milliseconds{0});
    };
    BENCHMARK("1000000 tasks")
    {
        return postAndRun<as::EventLoop>(kLargeBatch, std::chrono::milliseconds{0});
    };
}

TEST_CASE("EventLoop posts and runs delayed tasks", "[eventloop][delayed]")
{
    BENCHMARK("100000 tasks")
    {
        return postAndRun<as::EventLoop>(kSmallBatch, kDelay);
    };
    BENCHMARK("1000000 tasks")
    {
        return postAndRun<as::EventLoop>(kLargeBatch, kDelay);
    };
}

TEST_CASE("AsioExecutor posts and runs immediate tasks", "[asio][immediate]")
{
    BENCHMARK("100000 tasks")
    {
        return postAndRun<as::AsioExecutor>(kSmallBatch, std::chrono::milliseconds{0});
    };
    BENCHMARK("1000000 tasks")
    {
        return postAndRun<as::AsioExecutor>(kLargeBatch, std::chrono::milliseconds{0});
    };
}

TEST_CASE("AsioExecutor posts and runs delayed tasks", "[asio][delayed]")
{
    BENCHMARK("100000 tasks")
    {
        return postAndRun<as::AsioExecutor>(kSmallBatch, kDelay);
    };
    BENCHMARK("1000000 tasks")
    {
        return postAndRun<as::AsioExecutor>(kLargeBatch, kDelay);
    };
}

// NOLINTEND(readability-function-cognitive-complexity, misc-use-anonymous-namespace)

} // namespace
