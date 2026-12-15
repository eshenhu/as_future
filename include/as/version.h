// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <string_view>

namespace as {

/**
 * @brief The library version as a SemVer string.
 *
 * Keep this in sync with @c module(version) in MODULE.bazel.
 *
 * @return The version.
 */
[[nodiscard]] constexpr std::string_view version() noexcept
{
    return "0.1.0";
}

} // namespace as
