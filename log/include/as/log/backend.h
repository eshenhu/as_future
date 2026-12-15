// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/sink.h"

#include <memory>

namespace as::log {

/**
 * @brief Create the default sink.
 *
 * The sink is used until setSink() installs another one, and again after setSink(nullptr). This function is defined by
 * whichever of //log:spdlog, //log:stderr or //log:null the program links. The null sink discards every
 * message. The core library never links one of these itself.
 *
 * @return The default sink.
 */
[[nodiscard]] std::unique_ptr<Sink> createDefaultSink();

} // namespace as::log
