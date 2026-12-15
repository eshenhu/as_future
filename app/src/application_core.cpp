// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/detail/application_core.h"

#include "as/app/exit_code.h"
#include "as/assert.h"
#include "as/log/log.h"

#include <chrono>
#include <memory>
#include <mutex>
#include <utility>

namespace as::detail {

/// The two futures the core waits for.
enum class ApplicationCore::Step : unsigned char
{
    Start,
    Stop,
};

/// A link from a continuation to the core that survives the core. The core clears it before it dies, under the mutex, so
/// a continuation that is released late, on any thread, never touches a dead core.
struct ApplicationCore::Link
{
    std::mutex mutex;
    ApplicationCore* core = nullptr;
};

/// Captured by the continuation of `onStart` and `onStop`. It tells the core that the future is broken: a continuation
/// that is released without having run (AS-BK-001), which is the only sign of a broken future (there is no abandonment
/// signal, AS-BK-008). The release may happen on any thread, so the guard only posts the news to the executor.
class ApplicationCore::SettleGuard
{
public:
    SettleGuard(std::shared_ptr<Link> link, Step step) noexcept
        : m_link{std::move(link)}
        , m_step{step}
    {}

    ~SettleGuard()
    {
        if (m_link == nullptr || m_done) {
            return;
        }
        const std::scoped_lock lock{m_link->mutex};
        if (ApplicationCore* const core = m_link->core; core != nullptr) {
            core->m_context.post([core, step = m_step] { core->settled(step, true); });
        }
    }

    SettleGuard(const SettleGuard&) = delete;
    SettleGuard& operator=(const SettleGuard&) = delete;
    SettleGuard(SettleGuard&& other) noexcept
        : m_link{std::exchange(other.m_link, nullptr)}
        , m_step{other.m_step}
        , m_done{other.m_done}
    {}
    SettleGuard& operator=(SettleGuard&&) = delete;

    /// The future is ready: the continuation runs, so there is nothing to report on release.
    void done() noexcept
    {
        m_done = true;
    }

private:
    std::shared_ptr<Link> m_link;
    Step m_step;
    bool m_done = false;
};

ApplicationCore::ApplicationCore(std::shared_ptr<Executor> executor, const Options& options, StartCallback onStart, StopCallback onStop,
                                 std::chrono::milliseconds stopTimeout)
    : m_executor{executor}
    , m_options{options}
    , m_onStart{std::move(onStart)}
    , m_onStop{std::move(onStop)}
    , m_stopTimeout{stopTimeout}
    , m_link{std::make_shared<Link>()}
    , m_context{std::move(executor)}
{
    m_link->core = this;
}

ApplicationCore::~ApplicationCore()
{
    {
        const std::scoped_lock lock{m_link->mutex};
        m_link->core = nullptr;
    }
    m_timer.reset();
}

void ApplicationCore::start()
{
    m_started = true;
    m_context.post([this] {
        if (!m_onStart) {
            log::error("The application has no onStart: nothing to run");
            finish(ExitCode::Failure);
            return;
        }
        const Future<void> started = m_onStart(m_options);
        started.then(m_context, [guard = makeGuard(Step::Start), this]() mutable {
            guard.done();
            settled(Step::Start, false);
        });
    });
}

void ApplicationCore::stop(int exitCode)
{
    assertThat(m_started.load(), "Application::stop() called before the application started");
    {
        const std::scoped_lock lock{m_mutex};
        if (m_stopRequested) {
            log::info("Stop request with exit code {} ignored: the application is already stopping with exit code {}", exitCode,
                      m_exitCode);
            return;
        }
        m_stopRequested = true;
        m_exitCode = exitCode;
    }
    m_context.post([this] { beginStopIfReady(); });
}

Context& ApplicationCore::context() noexcept
{
    return m_context;
}

ApplicationCore::SettleGuard ApplicationCore::makeGuard(Step step)
{
    return SettleGuard{m_link, step};
}

void ApplicationCore::settled(Step step, bool broken)
{
    if (step == Step::Start) {
        startSettled(broken);
    } else {
        stopSettled(broken);
    }
}

void ApplicationCore::startSettled(bool broken)
{
    m_startSettled = true;
    if (broken) {
        log::error("The future of onStart is broken: stopping the application");
        const std::scoped_lock lock{m_mutex};
        if (!m_stopRequested) { // an earlier stop request keeps its exit code (AS-AP-013)
            m_stopRequested = true;
            m_exitCode = ExitCode::Failure;
        }
    }
    beginStopIfReady();
}

void ApplicationCore::stopSettled(bool broken)
{
    if (broken) {
        log::error("The future of onStop is broken: stopping the executor");
    }
    finish(requestedExitCode());
}

int ApplicationCore::requestedExitCode()
{
    const std::scoped_lock lock{m_mutex};
    return m_exitCode;
}

void ApplicationCore::beginStopIfReady()
{
    if (m_stopBegun || !m_startSettled) {
        return;
    }
    {
        const std::scoped_lock lock{m_mutex};
        if (!m_stopRequested) {
            return;
        }
    }
    m_stopBegun = true;
    runStop();
}

void ApplicationCore::runStop()
{
    if (!m_onStop) {
        finish(requestedExitCode());
        return;
    }
    if (m_stopTimeout > std::chrono::milliseconds::zero()) {
        m_timer = m_executor->makeTimer(m_stopTimeout, [this] {
            log::error("The application did not stop within the stop timeout of {} ms", m_stopTimeout.count());
            finish(ExitCode::StopTimeout);
            return false;
        });
        m_timer->start();
    }
    const Future<void> stopped = m_onStop();
    stopped.then(m_context, [guard = makeGuard(Step::Stop), this]() mutable {
        guard.done();
        settled(Step::Stop, false);
    });
}

void ApplicationCore::finish(int exitCode)
{
    if (m_finished) {
        return;
    }
    m_finished = true;
    if (m_timer != nullptr) {
        m_timer->stop();
    }
    m_executor->stop(exitCode);
}

} // namespace as::detail
