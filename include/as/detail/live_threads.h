// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

namespace as::detail {

/**
 * @brief Record that a Thread was constructed.
 *
 * Runtime::terminate() aborts while any recorded Thread exists (AS-RT-011).
 */
void threadConstructed() noexcept;

/**
 * @brief Record that a Thread was destroyed.
 */
void threadDestroyed() noexcept;

} // namespace as::detail
