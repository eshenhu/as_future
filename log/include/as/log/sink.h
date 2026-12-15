// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/context.h"
#include "as/log/level.h"

#include <source_location>
#include <string_view>

namespace as::log {

/**
 * @brief The replaceable destination that receives every delivered log message.
 *
 * Install one with setSink(). write() is called from every thread that logs, possibly at the same time, so an
 * implementation has to be thread-safe. It is called only for messages that passed the filter of their log context.
 *
 * @par Thread-safety
 * write() and flush() may be called from any thread, including at the same time.
 */
class Sink
{
public:
    Sink() = default;
    Sink(const Sink&) = delete;
    Sink& operator=(const Sink&) = delete;
    Sink(Sink&&) = delete;
    Sink& operator=(Sink&&) = delete;
    virtual ~Sink() = default;

    /**
     * @brief Receive one delivered message.
     *
     * @param context The log context of the message.
     * @param level The severity.
     * @param location The call site.
     * @param message The formatted text.
     */
    virtual void write(const Context& context, Level level, const std::source_location& location, std::string_view message) = 0;

    /**
     * @brief Write out every message the sink still buffers.
     *
     * A sink that writes synchronously need not override this. The default does nothing.
     */
    virtual void flush() {}
};

} // namespace as::log
