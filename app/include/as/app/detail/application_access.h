// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/app/application.h"
#include "as/app/detail/application_core.h"
#include "as/app/detail/builtin_options.h"
#include "as/executor_factory.h"

#include <chrono>
#include <memory>
#include <optional>

namespace as::detail {

/// What `Application::run()` needs from the private state of `Application`. Internal: not part of the public API.
struct ApplicationAccess
{
    /// Closes the configuration (AS-AP-002): every setter is a contract violation from now on.
    static void beginRun(Application& app) noexcept;

    /// The first step of `run()` (AS-AP-005): the built-in options and the parse of the command line (AS-AP-006 to
    /// AS-AP-009), with the version and description of `app`. It starts no runtime. Returns the exit code `run()` returns
    /// at once, or nothing if `run()` continues; the parsed options are then in `parsedOptions(app)`.
    [[nodiscard]] static std::optional<int> processBuiltins(Application& app, std::ostream& out, std::ostream& err, EnvLookup env);

    /// The whole of `Application::run()` (AS-AP-005), with the factory of the runtime generation as a parameter. `run()` passes
    /// `createDefaultExecutorFactory()`; a test passes another factory, for example one whose executor has no signal support.
    [[nodiscard]] static int run(Application& app, std::unique_ptr<ExecutorFactory> factory);

    /// Hands `onStart` over to the core, leaving it empty. It is empty if it was never set.
    [[nodiscard]] static Application::StartCallback takeOnStart(Application& app) noexcept;

    /// Hands `onStop` over to the core, leaving it empty. It is empty if it was never set.
    [[nodiscard]] static Application::StopCallback takeOnStop(Application& app) noexcept;

    [[nodiscard]] static std::chrono::milliseconds stopTimeout(const Application& app) noexcept;

    [[nodiscard]] static int argc(const Application& app) noexcept;

    [[nodiscard]] static const char* const* argv(const Application& app) noexcept;

    [[nodiscard]] static const Options& parsedOptions(const Application& app) noexcept;

    /// Makes `core` the target of `Application::stop()` and `Application::context()`.
    static void attach(Application& app, ApplicationCore& core);

    /// Ends what `attach` started. Call it before the core is destroyed.
    static void detach(Application& app);
};

} // namespace as::detail
