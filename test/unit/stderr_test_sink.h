// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/log.h"

#include <cstdio>
#include <format>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>

namespace as::testing_support {

/// A sink that writes `[ID] LEVEL file:line: message` to stderr, whatever backend the test binary links. Death tests install
/// it so that they can match the abort message even with `--//log:backend=//log:null`.
class StderrTestSink final : public as::log::Sink
{
public:
    void write(const as::log::Context& context, as::log::Level level, const std::source_location& location,
               std::string_view message) override
    {
        const std::string line =
            std::format("[{}] {} {}:{}: {}\n", context.id(), toString(level), location.file_name(), location.line(), message);
        std::ignore = std::fwrite(line.data(), 1, line.size(), stderr);
    }
};

/// Makes the default log destination of the test process stderr, regardless of the linked backend.
inline void installStderrTestSink()
{
    as::log::setSink(std::make_shared<StderrTestSink>());
}

} // namespace as::testing_support
