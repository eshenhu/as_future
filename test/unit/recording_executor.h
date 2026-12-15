// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/executor.h"

#include <chrono>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace as::testing_support {

/// An executor that forwards everything to another one, except `stop()`: it records the exit codes instead. A test can
/// then drive the executor underneath with `processEvents()` and read what the code under test asked for, because the
/// test executor offers no way to read the exit code of a stop.
class RecordingExecutor final : public as::Executor
{
public:
    explicit RecordingExecutor(std::shared_ptr<as::Executor> inner)
        : m_inner{std::move(inner)}
    {}

    /// The exit codes of every `stop()` so far, in order.
    [[nodiscard]] std::vector<int> stops() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_stops;
    }

    void post(Task task) noexcept override
    {
        m_inner->post(std::move(task));
    }

    void post(Delay delay, Task task) noexcept override
    {
        m_inner->post(delay, std::move(task));
    }

    [[nodiscard]] std::unique_ptr<as::Timer> makeTimer(as::Timer::Interval interval, as::Timer::Task task) override
    {
        return m_inner->makeTimer(interval, std::move(task));
    }

    [[nodiscard]] int run() override
    {
        return m_inner->run();
    }

    void stop() noexcept override
    {
        stop(0);
    }

    // A test double: if recording ran out of memory the test is lost anyway.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    void stop(int exitCode) noexcept override
    {
        const std::scoped_lock lock{m_mutex};
        m_stops.push_back(exitCode);
    }

    [[nodiscard]] bool poll() override
    {
        return m_inner->poll();
    }

    [[nodiscard]] std::chrono::milliseconds now() const noexcept override
    {
        return m_inner->now();
    }

    void setExceptionHandler(ExceptionHandler handler) noexcept override
    {
        m_inner->setExceptionHandler(std::move(handler));
    }

    [[nodiscard]] bool isThisThread() const noexcept override
    {
        return m_inner->isThisThread();
    }

    [[nodiscard]] bool isRunning() const noexcept override
    {
        return m_inner->isRunning();
    }

private:
    std::shared_ptr<as::Executor> m_inner;
    mutable std::mutex m_mutex;
    std::vector<int> m_stops;
};

} // namespace as::testing_support
