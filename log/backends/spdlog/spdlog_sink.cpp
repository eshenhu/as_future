// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/backend.h"

// The plan's named risk: spdlog formats with fmt unless it is told to use std::format, and a program must not link both
// (two formatting libraries, two sets of ABI-sensitive types). The BCR module selects the flavour with
// `--@spdlog//:use_fmt` and passes the matching define to every target that depends on it, so the flavour is checked here,
// in the one place that includes spdlog headers.
#ifndef SPDLOG_USE_STD_FORMAT
#error "spdlog must use std::format: build with --@spdlog//:use_fmt=false (set in .bazelrc)"
#endif
#ifdef SPDLOG_FMT_EXTERNAL
#error "spdlog is configured to use an external fmt, which the library does not link"
#endif

#include <spdlog/logger.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <format>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>

namespace as::log {

namespace {

spdlog::level::level_enum toSpdlogLevel(Level level)
{
    switch (level) {
    case Level::Fatal:
        return spdlog::level::critical;
    case Level::Error:
        return spdlog::level::err;
    case Level::Warn:
        return spdlog::level::warn;
    case Level::Info:
        return spdlog::level::info;
    case Level::Debug:
        return spdlog::level::debug;
    case Level::Verbose:
        return spdlog::level::trace;
    }
    return spdlog::level::off;
}

/// Writes `[time] [level] [file:line] [ID] message` to stderr through a private spdlog logger, in colour when stderr is a
/// terminal. The logger is not registered with spdlog's global registry, so the library leaves no global spdlog state behind.
class SpdlogSink final : public Sink
{
public:
    SpdlogSink()
        : m_logger("as", std::make_shared<spdlog::sinks::stderr_color_sink_mt>())
    {
        // Filtering is done per log context before a message gets here, so the logger lets everything through.
        m_logger.set_level(spdlog::level::trace);
        m_logger.set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [%s:%#] %v");
    }

    void write(const Context& context, Level level, const std::source_location& location, std::string_view message) override
    {
        const spdlog::source_loc where{location.file_name(), static_cast<int>(location.line()), location.function_name()};
        const std::string line = std::format("[{}] {}", context.id(), message);
        m_logger.log(where, toSpdlogLevel(level), spdlog::string_view_t{line});
    }

    void flush() override
    {
        m_logger.flush();
    }

private:
    spdlog::logger m_logger;
};

} // namespace

std::unique_ptr<Sink> createDefaultSink()
{
    return std::make_unique<SpdlogSink>();
}

} // namespace as::log
