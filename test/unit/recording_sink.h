// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/log.h"

#include <algorithm>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

namespace as::testing_support {

/// A log message as a test sink received it.
struct LoggedMessage
{
    std::string contextId;
    as::log::Level level;
    std::string text;
};

/// Keeps every message it receives. Thread-safe, as a sink has to be.
class RecordingSink final : public as::log::Sink
{
public:
    void write(const as::log::Context& context, as::log::Level level, const std::source_location& /*location*/,
               std::string_view message) override
    {
        const std::scoped_lock lock{m_mutex};
        m_messages.push_back({.contextId = std::string{context.id()}, .level = level, .text = std::string{message}});
    }

    [[nodiscard]] std::vector<LoggedMessage> messages() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_messages;
    }

private:
    mutable std::mutex m_mutex;
    std::vector<LoggedMessage> m_messages;
};

/// True when the captured log has an ASFT warning whose text contains `fragment`.
[[nodiscard]] inline bool hasWarnContaining(const std::vector<LoggedMessage>& messages, std::string_view fragment)
{
    return std::ranges::any_of(messages, [fragment](const LoggedMessage& message) {
        return message.contextId == "ASFT" && message.level == as::log::Level::Warn && message.text.find(fragment) != std::string::npos;
    });
}

} // namespace as::testing_support
