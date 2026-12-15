// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/runtime.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <utility>
#include <vector>

namespace as::stress {

/**
 * @brief Iterations of one racing round. High enough to hit the race windows often under TSAN, low enough that a test
 *        ends within a few seconds in every CI job (instruction.md section 9).
 */
inline constexpr int kRounds = 1000;

/** @brief Holds racing threads at a line until every one of them has started, so that they really overlap. */
class StartGate
{
public:
    void open() noexcept
    {
        m_open.store(true, std::memory_order_release);
    }

    void wait() const noexcept
    {
        while (!m_open.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
    }

private:
    std::atomic<bool> m_open{false};
};

/**
 * @brief Run each callable on its own thread, release them together, and join them all.
 *
 * Everything the callables captured by value is destroyed before this function returns, because a joined thread has
 * destroyed its callable. Synchronise with joins and gates only, never with sleep.
 */
template<typename... Callables>
void runConcurrently(Callables&&... callables)
{
    StartGate gate;
    std::vector<std::thread> threads;
    threads.reserve(sizeof...(Callables));
    (threads.emplace_back([&gate, task = std::forward<Callables>(callables)]() mutable {
        gate.wait();
        task();
    }),
     ...);
    gate.open();
    for (auto& thread : threads) {
        thread.join();
    }
}

/**
 * @brief Stress tests run under the default runtime with real as::Thread instances (the test runtime allows one
 *        executor, AS-RT-009). Start from a clean runtime generation, and end with one.
 */
class StressTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Runtime::terminate();
    }

    void TearDown() override
    {
        Runtime::terminate();
    }
};

} // namespace as::stress
