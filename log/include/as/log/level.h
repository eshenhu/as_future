// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace as::log {

/**
 * @brief The severity of a log message, from most to least severe.
 *
 * A smaller value is more severe. The levels are Fatal, Error, Warn, Info, Debug and Verbose.
 */
enum class Level : std::uint8_t
{
    Fatal,
    Error,
    Warn,
    Info,
    Debug,
    Verbose,
};

/**
 * @brief The upper-case name of @p level.
 *
 * For example, Warn is @c "WARN".
 *
 * @param level The severity.
 * @return The name.
 */
[[nodiscard]] constexpr std::string_view toString(Level level) noexcept
{
    constexpr std::array<std::string_view, 6> names = {"FATAL", "ERROR", "WARN", "INFO", "DEBUG", "VERBOSE"};
    return names[static_cast<std::size_t>(level)];
}

} // namespace as::log
