// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/adapters/asio_executor.h"

#include "as/assert.h"
#include "as/detail/timer.h"

#include <algorithm>
#include <csignal>
#include <cstddef>
#include <exception>
#include <map>
#include <tuple>
#include <utility>

#include <asio/post.hpp>
#include <asio/signal_set.hpp>

namespace as {

namespace {

// Longer waits are split, so that converting the remaining time to asio's resolution cannot overflow.
constexpr std::chrono::milliseconds maxWaitSlice = std::chrono::hours{1};

int signalNumber(PosixSignal signal) noexcept
{
    return signal == PosixSignal::Interrupt ? SIGINT : SIGTERM;
}

PosixSignal posixSignal(int number) noexcept
{
    return number == SIGINT ? PosixSignal::Interrupt : PosixSignal::Terminate;
}

} // namespace

// The POSIX part of the executor lives here only. asio's signal_set sets the default disposition when it removes the
// last registration of a signal, so the disposition from before is saved on the first registration and put back.
struct AsioExecutor::SignalState
{
    explicit SignalState(asio::io_context& context)
        : set{context}
    {}
    SignalState(const SignalState&) = delete;
    SignalState& operator=(const SignalState&) = delete;
    SignalState(SignalState&&) = delete;
    SignalState& operator=(SignalState&&) = delete;
    ~SignalState()
    {
        removeAll();
    }

    // NOLINTNEXTLINE(bugprone-exception-escape): asio::signal_set::clear() can throw, and that terminates by design.
    void removeAll() noexcept
    {
        set.clear();
        for (const auto& [signal, previous] : saved) {
            sigaction(signalNumber(signal), &previous, nullptr);
        }
        saved.clear();
    }

    asio::signal_set set;
    Handlers handlers;
    std::map<PosixSignal, struct sigaction> saved; ///< The disposition from before, for each registered signal.
    bool waiting = false;                          ///< An async_wait is pending on the set.
};

AsioExecutor::AsioExecutor(SlowTaskLimits limits)
    : m_runner{limits}
    , m_keepWaiting{asio::make_work_guard(m_ioContext)}
{}

AsioExecutor::AsioExecutor(SlowTaskLimits limits, Clock clock)
    : m_runner{limits, std::move(clock)}
    , m_keepWaiting{asio::make_work_guard(m_ioContext)}
{}

AsioExecutor::~AsioExecutor() = default;

void AsioExecutor::post(Task task) noexcept
{
    post(Delay::zero(), std::move(task));
}

void AsioExecutor::post(Delay delay, Task task) noexcept
{
    std::ignore = m_runner.post(now(), delay, std::move(task));
    wakeUp();
}

std::unique_ptr<Timer> AsioExecutor::makeTimer(Timer::Interval interval, Timer::Task task)
{
    return detail::createTimer(m_runner, interval, std::move(task));
}

int AsioExecutor::run()
{
    const detail::TaskRunner::Running running{m_runner};
    while (!m_runner.stopRequested()) {
        if (!m_runner.runNextDue(now())) {
            waitForWork();
        }
    }
    return m_runner.exitCode();
}

void AsioExecutor::stop() noexcept
{
    stop(0);
}

void AsioExecutor::stop(int exitCode) noexcept
{
    m_runner.stop(exitCode);
    wakeUp();
}

bool AsioExecutor::poll()
{
    const detail::TaskRunner::Running running{m_runner};
    const bool ranTask = m_runner.runPostedAndDue(now());
    const bool ranHandler = pollHandlers();
    return ranTask || ranHandler;
}

std::chrono::milliseconds AsioExecutor::now() const noexcept
{
    return m_runner.now();
}

void AsioExecutor::setExceptionHandler(ExceptionHandler handler) noexcept
{
    m_runner.setExceptionHandler(std::move(handler));
}

bool AsioExecutor::isThisThread() const noexcept
{
    return m_runner.isThisThread();
}

bool AsioExecutor::isRunning() const noexcept
{
    return m_runner.isRunning();
}

void AsioExecutor::setSignalHandlers(Handlers handlers)
{
    assertThat(!isRunning() || isThisThread(), "AsioExecutor::setSignalHandlers() called from a thread other than the "
                                               "executor's while it runs");
    for (const auto& [signal, handler] : handlers) {
        assertThat(static_cast<bool>(handler), "AsioExecutor::setSignalHandlers() called with an empty handler");
    }
    if (!m_signals) {
        if (handlers.empty()) {
            return;
        }
        m_signals = std::make_unique<SignalState>(m_ioContext);
    }
    SignalState& state = *m_signals;
    for (auto it = state.saved.begin(); it != state.saved.end();) {
        if (handlers.contains(it->first)) {
            ++it;
            continue;
        }
        const int number = signalNumber(it->first);
        state.set.remove(number);
        sigaction(number, &it->second, nullptr);
        it = state.saved.erase(it);
    }
    for (const auto& entry : handlers) {
        if (state.saved.contains(entry.first)) {
            continue;
        }
        const int number = signalNumber(entry.first);
        struct sigaction previous = {};
        sigaction(number, nullptr, &previous);
        state.set.add(number);
        state.saved.emplace(entry.first, previous);
    }
    state.handlers = std::move(handlers);
    if (!state.handlers.empty() && !state.waiting) {
        armSignalWait();
    }
}

void AsioExecutor::armSignalWait()
{
    m_signals->waiting = true;
    m_signals->set.async_wait([this](const std::error_code& error, int number) {
        SignalState& state = *m_signals;
        state.waiting = false;
        if (!error) {
            const PosixSignal signal = posixSignal(number);
            if (const auto handler = state.handlers.find(signal); handler != state.handlers.end()) {
                post([call = handler->second, signal] { call(signal); });
            }
        }
        if (!state.handlers.empty()) {
            armSignalWait();
        }
    });
}

asio::io_context& AsioExecutor::ioContext() noexcept
{
    return m_ioContext;
}

void AsioExecutor::discardQueuedTasks() noexcept
{
    m_runner.discardQueued();
}

void AsioExecutor::wakeUp() noexcept
{
    // At most one wake-up handler is pending, so a poll()-only executor does not collect them.
    if (m_wakeUpPending.exchange(true)) {
        return;
    }
    asio::post(m_ioContext, [this] {
        m_wakeUpPending.store(false);
        ++m_wakeUpsRun;
    });
}

void AsioExecutor::waitForWork()
{
    try {
        if (const auto due = m_runner.nextDueTime()) {
            std::ignore = m_ioContext.run_one_for(std::min(*due - now(), maxWaitSlice));
        } else {
            std::ignore = m_ioContext.run_one();
        }
    } catch (...) {
        m_runner.handleException(std::current_exception());
    }
}

bool AsioExecutor::pollHandlers()
{
    bool ranHandler = false;
    while (!m_runner.stopRequested()) {
        const std::uint64_t wakeUpsBefore = m_wakeUpsRun;
        std::size_t ran = 0;
        try {
            ran = m_ioContext.poll_one();
        } catch (...) {
            ranHandler = true;
            m_runner.handleException(std::current_exception());
            continue;
        }
        if (ran == 0) {
            break;
        }
        ranHandler = ranHandler || m_wakeUpsRun == wakeUpsBefore;
    }
    return ranHandler;
}

AsioExecutorFactory::AsioExecutorFactory(SlowTaskLimits limits)
    : m_limits{limits}
{}

AsioExecutorFactory::AsioExecutorFactory(SlowTaskLimits limits, AsioExecutor::Clock clock)
    : m_limits{limits}
    , m_clock{std::move(clock)}
{}

std::shared_ptr<Executor> AsioExecutorFactory::makeExecutor()
{
    if (m_clock) {
        return std::make_shared<AsioExecutor>(m_limits, m_clock);
    }
    return std::make_shared<AsioExecutor>(m_limits);
}

} // namespace as
