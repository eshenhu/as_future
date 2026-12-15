// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/detail/builtin_options.h"

#include "as/app/exit_code.h"
#include "as/log/context.h"
#include "as/log/level.h"
#include "as/log/log.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <ostream>
#include <utility>

namespace as::detail {

namespace {

constexpr std::string_view logLevelVariable = "AS_LOG_LEVEL";

/// The accepted level names, in the order the messages list them.
constexpr std::array levelNames = {
    std::pair{std::string_view{"verbose"}, log::Level::Verbose}, std::pair{std::string_view{"debug"}, log::Level::Debug},
    std::pair{std::string_view{"info"}, log::Level::Info},       std::pair{std::string_view{"warn"}, log::Level::Warn},
    std::pair{std::string_view{"error"}, log::Level::Error},     std::pair{std::string_view{"fatal"}, log::Level::Fatal},
};

std::string toLower(std::string_view text)
{
    std::string lower{text};
    std::ranges::transform(lower, lower.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return lower;
}

/// Matches `text` with a level name, ignoring case (AS-AP-008).
std::optional<log::Level> parseLevel(std::string_view text)
{
    const std::string lower = toLower(text);
    for (const auto& [name, level] : levelNames) {
        if (lower == name) {
            return level;
        }
    }
    return std::nullopt;
}

void printUsage(const Options& options, const BuiltinContext& context, std::ostream& to)
{
    if (!context.description.empty()) {
        to << context.description << "\n\n";
    }
    options.printHelp(to);
}

/// Reports a level that is not one of the six names, with the source that it came from.
void reportInvalidLevel(std::ostream& err, std::string_view source, std::string_view text)
{
    err << "Invalid log level \"" << text << "\" in " << source << ": use";
    const char* separator = " ";
    for (const auto& [name, level] : levelNames) {
        err << separator << name;
        separator = ", ";
    }
    err << ".\n";
}

} // namespace

std::optional<std::string> processEnvironment(std::string_view name)
{
    const std::string key{name};
    // NOLINTNEXTLINE(concurrency-mt-unsafe): read once, before any thread of the application exists.
    const char* value = std::getenv(key.c_str());
    return value == nullptr ? std::nullopt : std::optional<std::string>{value};
}

std::optional<int> processBuiltinOptions(Options& options, int argc, const char* const* argv, const BuiltinContext& context)
{
    declareBuiltinOption(options, "help,h", "print this help and exit", OptionKind::Bool);
    declareBuiltinOption(options, "version,v", "print the version and exit", OptionKind::Bool);
    declareBuiltinOption(options, "log-level", "verbose, debug, info, warn, error or fatal; AS_LOG_LEVEL overrides it", OptionKind::String);

    if (const auto parsed = options.parse(argc, argv); !parsed) {
        context.err << "Error: " << parsed.error().message << "\n\n";
        printUsage(options, context, context.err);
        return ExitCode::Failure;
    }
    if (options.isSpecified("help")) {
        printUsage(options, context, context.out);
        return ExitCode::Success;
    }
    if (options.isSpecified("version")) {
        context.out << context.version << '\n';
        return ExitCode::Success;
    }

    // The environment variable wins over the option (AS-AP-008), but both are checked, so a typo never goes unnoticed.
    std::optional<log::Level> chosen;
    if (options.isSpecified("log-level")) {
        const auto text = options.value<std::string>("log-level", "");
        chosen = parseLevel(text);
        if (!chosen) {
            reportInvalidLevel(context.err, "--log-level", text);
            return ExitCode::Failure;
        }
    }
    if (const std::optional<std::string> env = context.env(logLevelVariable); env && !env->empty()) {
        chosen = parseLevel(*env);
        if (!chosen) {
            reportInvalidLevel(context.err, logLevelVariable, *env);
            return ExitCode::Failure;
        }
    }
    if (chosen) {
        log::defaultContext().setLevel(*chosen);
    }
    return std::nullopt;
}

} // namespace as::detail
