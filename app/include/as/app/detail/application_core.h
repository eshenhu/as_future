// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/app/options.h"
#include "as/context.h"
#include "as/executor.h"
#include "as/function.h"
#include "as/future.h"
#include "as/timer.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

namespace as::detail {

/// The start and stop logic of `Application` (docs/spec.md, AS-AP-010 to AS-AP-013 and AS-AP-016). Internal: not part
/// of the public API of `//app`, and `Application::run()` is a thin wrapper over it (plan Q78).
///
/// The core takes the executor it runs on, so a test drives it with a `TestExecutor` and its virtual clock. It never
/// blocks and never starts a runtime: the caller runs the executor, and the core stops it with the exit code.
///
/// Thread-safety: `start()` and the destructor run on the thread that drives the executor. `stop()` may be called from
/// any thread. Everything else runs as tasks on the executor.
class ApplicationCore
{
public:
    using StartCallback = MoveOnlyFunction<Future<void>(const Options&)>;
    using StopCallback = MoveOnlyFunction<Future<void>()>;

    /// @param executor The executor the application runs on, which the core stops with the exit code.
    /// @param options The parsed options, which `onStart` receives. Must outlive the core.
    /// @param onStart The start step. Empty means it was never set.
    /// @param onStop The stop step. Empty means the executor stops at once.
    /// @param stopTimeout How long the future of `onStop` may take. Zero or negative means unlimited.
    ApplicationCore(std::shared_ptr<Executor> executor, const Options& options, StartCallback onStart, StopCallback onStop,
                    std::chrono::milliseconds stopTimeout);

    /// Must run on the thread that drives the executor, or while the executor does not run (see `~Context()`).
    ~ApplicationCore();

    ApplicationCore(const ApplicationCore&) = delete;
    ApplicationCore& operator=(const ApplicationCore&) = delete;
    ApplicationCore(ApplicationCore&&) = delete;
    ApplicationCore& operator=(ApplicationCore&&) = delete;

    /// Posts `onStart` to the executor. Without an `onStart` the task logs an error and stops the executor with
    /// `ExitCode::Failure`, and `onStop` is not called. Call it once, before the executor runs.
    void start();

    /// Requests the stop (AS-AP-010). The first call wins; a later call is logged at Info and has no effect. Calling it
    /// before `start()` is a contract violation. Any thread.
    void stop(int exitCode);

    /// The context on the executor of the application (AS-AP-017).
    [[nodiscard]] Context& context() noexcept;

private:
    struct Link;
    class SettleGuard;
    enum class Step : unsigned char;

    [[nodiscard]] SettleGuard makeGuard(Step step);
    [[nodiscard]] int requestedExitCode();
    void settled(Step step, bool broken);
    void startSettled(bool broken);
    void stopSettled(bool broken);
    void beginStopIfReady();
    void runStop();
    void finish(int exitCode);

    std::shared_ptr<Executor> m_executor;
    const Options& m_options;
    StartCallback m_onStart;
    StopCallback m_onStop;
    std::chrono::milliseconds m_stopTimeout;

    std::atomic<bool> m_started{false};
    std::shared_ptr<Link> m_link; ///< Lets a released continuation find the core, or learn that it is gone.

    std::mutex m_mutex; ///< Guards the two members below, which `stop()` sets from any thread.
    bool m_stopRequested = false;
    int m_exitCode = 0;

    // The members below belong to the executor thread.
    bool m_startSettled = false;
    bool m_stopBegun = false;
    bool m_finished = false;
    std::unique_ptr<Timer> m_timer;

    Context m_context; ///< Declared last, so it is destroyed first.
};

} // namespace as::detail
