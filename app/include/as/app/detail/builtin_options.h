// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/app/options.h"

#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace as::detail {

/// Looks up an environment variable. Returns nothing if it is not set.
using EnvLookup = std::function<std::optional<std::string>(std::string_view name)>;

/// The environment of the process (`std::getenv`).
[[nodiscard]] std::optional<std::string> processEnvironment(std::string_view name);

/// What `processBuiltinOptions` needs besides the options and the command line.
struct BuiltinContext
{
    std::string_view version;     ///< The text of `--version` (AS-AP-007).
    std::string_view description; ///< Printed before the options by `--help` and by the usage after a parse error.
    EnvLookup env;                ///< Where `AS_LOG_LEVEL` is read from.
    std::ostream& out;            ///< Stdout: `--help` and `--version`.
    std::ostream& err;            ///< Stderr: every error message.
};

/// The step of `Application::run()` that runs before any runtime is started (AS-AP-005): it declares the built-in
/// options, parses the command line, and acts on `--help`, `--version`, `--log-level` and `AS_LOG_LEVEL` (AS-AP-006 to
/// AS-AP-009). It starts no runtime and creates no executor.
///
/// A user option with the name of a built-in option is a contract violation, which `Options::add` reports (AS-OP-003).
/// After a `std::nullopt` result the user's options are parsed and can be read from `options`.
///
/// @param options The user's options. The built-in options are declared on it, so call this once per `Options`.
/// @param argc Number of entries in `argv`.
/// @param argv The command line, `main` convention.
/// @param context Version and description text, environment lookup and output streams.
/// @return The exit code `run()` returns at once, or nothing if `run()` continues.
[[nodiscard]] std::optional<int> processBuiltinOptions(Options& options, int argc, const char* const* argv, const BuiltinContext& context);

} // namespace as::detail
