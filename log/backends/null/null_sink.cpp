// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/backend.h"

#include <memory>
#include <source_location>
#include <string_view>

namespace as::log {

namespace {

/// Discards every message.
class NullSink final : public Sink
{
public:
    void write(const Context& /*context*/, Level /*level*/, const std::source_location& /*location*/, std::string_view /*message*/) override
    {}
};

} // namespace

std::unique_ptr<Sink> createDefaultSink()
{
    return std::make_unique<NullSink>();
}

} // namespace as::log
