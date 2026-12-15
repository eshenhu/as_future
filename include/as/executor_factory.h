// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <memory>

namespace as {

class Executor;

/**
 * @brief Creates the executor of each thread.
 *
 * The runtime holds one factory per generation, and asks it for an executor the first time a thread calls
 * Executor::thisThread() in that generation. A factory decides which Executor implementation the threads use, and
 * with which settings.
 *
 * @par Thread-safety
 * makeExecutor() is called on the thread that needs the executor, possibly on several threads at the same time, so an
 * implementation must be thread-safe.
 *
 * @code{.cpp}
 * class MyFactory final : public as::ExecutorFactory
 * {
 * public:
 *     std::shared_ptr<as::Executor> makeExecutor() override
 *     {
 *         return std::make_shared<as::EventLoop>();
 *     }
 * };
 *
 * as::Runtime::initialize(std::make_unique<MyFactory>());
 * @endcode
 *
 * @see Runtime, Executor::thisThread()
 */
class ExecutorFactory
{
public:
    virtual ~ExecutorFactory() = default;

    ExecutorFactory(const ExecutorFactory&) = delete;
    ExecutorFactory& operator=(const ExecutorFactory&) = delete;
    ExecutorFactory(ExecutorFactory&&) = delete;
    ExecutorFactory& operator=(ExecutorFactory&&) = delete;

    /**
     * @brief Create the executor of the calling thread.
     *
     * This method is called by Executor::thisThread(), on the thread whose executor it creates, once per thread and
     * generation. The returned executor is not running; the thread drives it with run() or poll().
     *
     * Returning a null executor is a contract violation: Executor::thisThread() aborts.
     *
     * @return The new executor.
     */
    [[nodiscard]] virtual std::shared_ptr<Executor> makeExecutor() = 0;

protected:
    ExecutorFactory() = default;
};

/**
 * @brief Create the default executor factory.
 *
 * The runtime calls this function when Executor::thisThread() starts a generation without Runtime::initialize().
 *
 * This function is defined by the factory target that the program links through the @c label_flag
 * @c //executor:default_factory: @c //adapters/asio:factory by default, or @c //executor:event_loop. The core library never links a factory
 * itself, so a program that calls Executor::thisThread() without depending on @c //executor:default_factory fails to link.
 *
 * @return The default factory. Returning null is a contract violation.
 */
[[nodiscard]] std::unique_ptr<ExecutorFactory> createDefaultExecutorFactory();

} // namespace as
