// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/executor_factory.h"

#include <memory>

namespace as {

/**
 * @brief The process-wide component that decides how each thread's executor is created.
 *
 * The runtime is process-wide. It holds the ExecutorFactory of the current generation, which Executor::thisThread()
 * uses to create the executor of each thread on first use. initialize() starts a generation with a given factory, and
 * terminate() ends it. Executors created in one generation are never handed out in a later one: after terminate() and
 * a new initialize(), every thread gets a new executor.
 *
 * Without initialize(), the first Executor::thisThread() starts a generation with the default factory, selected at
 * build time by the @c label_flag @c //executor:default_factory. The same happens on the first
 * Executor::thisThread() after terminate().
 *
 * @par Thread-safety
 * All members are thread-safe, and may run at the same time as Executor::thisThread() on other threads. Ending a
 * generation does not stop or destroy the executors that other threads still hold.
 *
 * A test fixture typically starts a generation per test, so that every test gets fresh executors:
 * @code{.cpp}
 * class MyTest : public ::testing::Test
 * {
 * protected:
 *     void SetUp() override
 *     {
 *         as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
 *     }
 *
 *     void TearDown() override
 *     {
 *         as::Runtime::terminate();
 *     }
 * };
 *
 * TEST_F(MyTest, Example)
 * {
 *     const std::shared_ptr<as::Executor>& executor = as::Executor::thisThread(); // new in every test
 *     executor->post([] { std::puts("hello"); });
 *     std::ignore = executor->poll();
 * }
 * @endcode
 *
 * @see ExecutorFactory, Executor::thisThread()
 */
class Runtime
{
public:
    Runtime() = delete;

    /**
     * @brief Start a generation.
     *
     * This method makes @p factory create the executor of each thread that calls Executor::thisThread() from now on,
     * until terminate(). The calling thread becomes the main thread of the generation: this method calls
     * Executor::mainThread(), which creates the executor of the calling thread.
     *
     * Calling this method while a generation is active is a contract violation, also when that generation was started
     * implicitly by Executor::thisThread(); call terminate() first. Passing a null factory is a contract violation.
     *
     * @param factory The factory of the new generation.
     */
    static void initialize(std::unique_ptr<ExecutorFactory> factory) noexcept;

    /**
     * @brief End the current generation.
     *
     * This method releases the factory of the current generation, and the executor that the calling thread got from
     * it, unless that executor is running on the calling thread (terminate() was called from one of its tasks). Other
     * threads release their executor of the ended generation on their next Executor::thisThread() call, or when they
     * exit. The next Executor::thisThread() without a new initialize() starts a generation with the default factory.
     *
     * Terminating when no generation is active is a no-op. Calling this method while any Thread exists (constructed and
     * not yet destroyed) is a contract violation, because that thread would keep running an executor of the ended
     * generation.
     */
    static void terminate() noexcept;
};

} // namespace as
