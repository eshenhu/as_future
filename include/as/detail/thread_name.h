// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <string>

namespace as::detail {

/**
 * @brief Set the operating-system name of the calling thread.
 *
 * On macOS a thread can only name itself, so this names the calling thread on every platform. The caller cuts @p name
 * to the platform limit (15 bytes on Linux).
 *
 * @param name The new name.
 */
void setThisThreadName(const std::string& name) noexcept;

/**
 * @brief Get the operating-system name of the calling thread.
 *
 * @return The name, or an empty string if the platform cannot report it.
 */
[[nodiscard]] std::string thisThreadName();

} // namespace as::detail
