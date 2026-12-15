// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/backend.h"

#include <cstdio>
#include <format>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>

namespace as::log {

namespace {

/// Writes `[ID] LEVEL file:line: message` to stderr, one line per message.
class StderrSink final : public Sink
{
public:
    void write(const Context& context, Level level, const std::source_location& location, std::string_view message) override
    {
        // One fwrite per message, so lines from different threads do not interleave.
        const std::string line =
            std::format("[{}] {} {}:{}: {}\n", context.id(), toString(level), location.file_name(), location.line(), message);
        std::ignore = std::fwrite(line.data(), 1, line.size(), stderr);
    }
};

} // namespace

std::unique_ptr<Sink> createDefaultSink()
{
    return std::make_unique<StderrSink>();
}

} // namespace as::log
