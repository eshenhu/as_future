// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/application.h"

#include "as/app/detail/application_access.h"
#include "as/app/detail/application_core.h"
#include "as/app/exit_code.h"
#include "as/assert.h"
#include "as/executor.h"
#include "as/executor_factory.h"
#include "as/log/log.h"
#include "as/runtime.h"
#include "as/signal_capable.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <string_view>
#include <utility>

namespace as {

Application::Application(int argc, const char** argv)
    : m_argc{argc}
    , m_argv{argv}
{}

Application::~Application() = default;

void Application::setDescription(std::string_view text)
{
    assertConfigurable("setDescription()");
    m_description = text;
}

void Application::setVersion(std::string_view text)
{
    assertConfigurable("setVersion()");
    m_version = text;
}

void Application::setStopTimeout(std::chrono::milliseconds timeout)
{
    assertConfigurable("setStopTimeout()");
    m_stopTimeout = timeout;
}

Options& Application::options()
{
    assertConfigurable("options()");
    return m_options;
}

void Application::setOnStart(StartCallback f)
{
    assertConfigurable("onStart()");
    assertThat(!m_onStart, "Application::onStart() called twice");
    m_onStart = std::move(f);
}

void Application::setOnStop(StopCallback f)
{
    assertConfigurable("onStop()");
    assertThat(!m_onStop, "Application::onStop() called twice");
    m_onStop = std::move(f);
}

int Application::run()
{
    return detail::ApplicationAccess::run(*this, createDefaultExecutorFactory());
}

void Application::stop(int exitCode)
{
    const std::scoped_lock lock{m_coreMutex};
    if (m_core == nullptr) {
        assertThat(m_ranOnce.load(), "Application::stop() called before run()");
        log::info("Stop request with exit code {} ignored: the application is not running", exitCode);
        return;
    }
    m_core->stop(exitCode);
}

Context& Application::context()
{
    const std::scoped_lock lock{m_coreMutex};
    assertThat(m_core != nullptr, "Application::context() is only valid while run() is running");
    return m_core->context();
}

void Application::assertConfigurable(const char* what) const
{
    assertThat(!m_ranOnce.load(), "Application::{} called after run() started", what);
}

namespace detail {

namespace {

/// Ends the runtime generation of `run()` last, also when the executor throws (AS-AP-019).
class GenerationGuard
{
public:
    GenerationGuard() = default;
    GenerationGuard(const GenerationGuard&) = delete;
    GenerationGuard& operator=(const GenerationGuard&) = delete;
    GenerationGuard(GenerationGuard&&) = delete;
    GenerationGuard& operator=(GenerationGuard&&) = delete;
    ~GenerationGuard()
    {
        Runtime::terminate();
    }
};

/// Makes `core` the target of `Application::stop()` and `context()`, and ends that when it goes out of scope.
class AttachGuard
{
public:
    AttachGuard(Application& app, ApplicationCore& core)
        : m_app{app}
    {
        ApplicationAccess::attach(m_app, core);
    }
    AttachGuard(const AttachGuard&) = delete;
    AttachGuard& operator=(const AttachGuard&) = delete;
    AttachGuard(AttachGuard&&) = delete;
    AttachGuard& operator=(AttachGuard&&) = delete;
    ~AttachGuard()
    {
        ApplicationAccess::detach(m_app);
    }

private:
    Application& m_app;
};

/// The termination handlers of `run()` (AS-AP-014, AS-AP-015). Installs them if the executor can, and removes them when it
/// goes out of scope, so a throwing executor leaves no handler behind. Handlers call into the core, so the guard must go
/// out of scope before the core does.
class TerminationHandlers
{
public:
    TerminationHandlers(Executor& executor, ApplicationCore& core)
        : m_signals{dynamic_cast<SignalCapable*>(&executor)}
    {
        if (m_signals == nullptr) {
            log::warn("The executor of the main thread has no signal support: SIGINT and SIGTERM are not handled");
            return;
        }
        const auto handler = [&core](PosixSignal signal) {
            log::info("Termination request ({}): stopping the application", signal == PosixSignal::Interrupt ? "SIGINT" : "SIGTERM");
            core.stop(ExitCode::Success);
        };
        m_signals->setSignalHandlers({{PosixSignal::Interrupt, handler}, {PosixSignal::Terminate, handler}});
    }
    TerminationHandlers(const TerminationHandlers&) = delete;
    TerminationHandlers& operator=(const TerminationHandlers&) = delete;
    TerminationHandlers(TerminationHandlers&&) = delete;
    TerminationHandlers& operator=(TerminationHandlers&&) = delete;
    ~TerminationHandlers()
    {
        if (m_signals != nullptr) {
            m_signals->setSignalHandlers({});
        }
    }

private:
    SignalCapable* m_signals;
};

} // namespace

int ApplicationAccess::run(Application& app, std::unique_ptr<ExecutorFactory> factory)
{
    assertThat(!app.m_ranOnce.load(), "Application::run() called twice on the same object");
    beginRun(app);
    if (const std::optional<int> early = processBuiltins(app, std::cout, std::cerr, processEnvironment); early.has_value()) {
        return *early;
    }
    app.m_options.freeze();

    // From here on, everything that is started is ended in the reverse order, also when the executor throws (AS-AP-019).
    Runtime::initialize(std::move(factory)); // aborts when a generation is active (AS-RT-005, AS-RT-012)
    const GenerationGuard generation;
    // A copy, not the reference mainThread() returns: that refers to storage that a later generation on this thread replaces.
    const std::shared_ptr<Executor> executor = Executor::mainThread(); // NOLINT(performance-unnecessary-copy-initialization)
    ApplicationCore core{executor, app.m_options, takeOnStart(app), takeOnStop(app), stopTimeout(app)};
    const AttachGuard attached{app, core};
    const TerminationHandlers handlers{*executor, core};
    core.start();
    return executor->run();
}

void ApplicationAccess::beginRun(Application& app) noexcept
{
    app.m_ranOnce = true;
}

std::optional<int> ApplicationAccess::processBuiltins(Application& app, std::ostream& out, std::ostream& err, EnvLookup env)
{
    const BuiltinContext context{
        .version = app.m_version,
        .description = app.m_description,
        .env = std::move(env),
        .out = out,
        .err = err,
    };
    return processBuiltinOptions(app.m_options, app.m_argc, app.m_argv, context);
}

Application::StartCallback ApplicationAccess::takeOnStart(Application& app) noexcept
{
    return std::move(app.m_onStart);
}

Application::StopCallback ApplicationAccess::takeOnStop(Application& app) noexcept
{
    return std::move(app.m_onStop);
}

std::chrono::milliseconds ApplicationAccess::stopTimeout(const Application& app) noexcept
{
    return app.m_stopTimeout;
}

int ApplicationAccess::argc(const Application& app) noexcept
{
    return app.m_argc;
}

const char* const* ApplicationAccess::argv(const Application& app) noexcept
{
    return app.m_argv;
}

const Options& ApplicationAccess::parsedOptions(const Application& app) noexcept
{
    return app.m_options;
}

void ApplicationAccess::attach(Application& app, ApplicationCore& core)
{
    const std::scoped_lock lock{app.m_coreMutex};
    assertThat(app.m_core == nullptr, "Application attached to two cores");
    app.m_core = &core;
}

void ApplicationAccess::detach(Application& app)
{
    const std::scoped_lock lock{app.m_coreMutex};
    app.m_core = nullptr;
}

} // namespace detail

} // namespace as
