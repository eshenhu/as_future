// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

namespace as {

/**
 * @brief The exit codes that Application itself produces (AS-AP-018).
 *
 * A caller may pass any other @c int to Application::stop().
 */
struct ExitCode
{
    ExitCode() = delete;

    static constexpr int Success = 0;       ///< A normal stop, and `--help` and `--version`.
    static constexpr int Failure = 1;       ///< A command line that does not parse, a missing or broken `onStart`.
    static constexpr int StopTimeout = 124; ///< The future of `onStop` was not ready within the stop timeout.
};

} // namespace as
