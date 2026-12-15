// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/level.h"

#include <atomic>
#include <string_view>

namespace as::log {

/**
 * @brief A named, short-ID log context that groups log messages and carries its own level filter.
 *
 * A log context is not an @c as::Context. It has an identity, so it can be neither copied nor moved. Define one once
 * with @c AS_LOG_DEFINE_CONTEXT and declare it in other files with @c AS_LOG_USE_CONTEXT. The id and the description
 * must outlive the log context, which is the case for the string literals the macros take. A new log context starts at
 * Info, so Debug and Verbose are not delivered until the level is raised.
 *
 * @par Thread-safety
 * level() and setLevel() may be called from any thread.
 */
class Context
{
public:
    constexpr Context(std::string_view id, std::string_view description) noexcept
        : m_id{id}
        , m_description{description}
    {}

    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    Context(Context&&) = delete;
    Context& operator=(Context&&) = delete;
    ~Context() = default;

    /** @brief The short identifier written with every message, for example @c "NET". */
    [[nodiscard]] constexpr std::string_view id() const noexcept
    {
        return m_id;
    }

    /** @brief The description of this log context. */
    [[nodiscard]] constexpr std::string_view description() const noexcept
    {
        return m_description;
    }

    /** @brief The filter level. A less severe message is neither formatted nor delivered. Starts at Info. */
    [[nodiscard]] Level level() const noexcept
    {
        return m_level.load(std::memory_order_relaxed);
    }

    /** @brief Change the filter level. Safe to call from any thread. */
    void setLevel(Level level) noexcept
    {
        m_level.store(level, std::memory_order_relaxed);
    }

    /** @brief Report whether a message at @p level passes the filter. */
    [[nodiscard]] bool isEnabled(Level level) const noexcept
    {
        return level <= this->level();
    }

private:
    std::string_view m_id;
    std::string_view m_description;
    std::atomic<Level> m_level{Level::Info};
};

} // namespace as::log

/** @brief Define a log context at namespace scope. Use it once per log context, in a source file. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the macro stringizes nothing but must expand to a definition.
#define AS_LOG_DEFINE_CONTEXT(name, id, desc)                                                                                              \
    constinit ::as::log::Context name                                                                                                      \
    {                                                                                                                                      \
        (id), (desc)                                                                                                                       \
    }

/** @brief Declare a log context that is defined in another file with @c AS_LOG_DEFINE_CONTEXT. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the macro must expand to a declaration.
#define AS_LOG_USE_CONTEXT(name) extern ::as::log::Context name
