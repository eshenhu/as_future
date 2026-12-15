// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/format.h"
#include "as/log/context.h"
#include "as/log/level.h"
#include "as/log/sink.h"

#include <format>
#include <memory>
#include <source_location>
#include <string_view>
#include <type_traits>
#include <utility>

/**
 * @brief The logging facade.
 *
 * Every level has two forms. @c as::log::info(logContext, "fmt", args...) logs under that log context, and
 * @c as::log::info("fmt", args...) logs under the default log context. The format string is checked against the
 * arguments at compile time, and the call site is recorded. A message less severe than the filter of its log context
 * is neither formatted nor delivered. Logging at Fatal does not terminate the process.
 */
namespace as::log {

/**
 * @brief Replace the sink.
 *
 * @c nullptr restores the default sink. A message logged after this returns goes to the new sink only. Safe to call
 * from any thread.
 *
 * @param sink The new sink, or @c nullptr for the default.
 */
void setSink(std::shared_ptr<Sink> sink);

/**
 * @brief Flush the active sink.
 *
 * This calls Sink::flush(). Safe to call from any thread.
 */
void flush();

/**
 * @brief The log context of calls that name none.
 *
 * Its id is @c DFLT and its description is @c default.
 */
[[nodiscard]] Context& defaultContext() noexcept;

/**
 * @brief The log context the library logs its own messages under.
 *
 * Its id is @c ASFT.
 */
[[nodiscard]] Context& libraryContext() noexcept;

namespace detail {

template<typename... Args>
using Format = ::as::detail::FormatString<std::type_identity_t<Args>...>;

void deliver(const Context& context, Level level, const std::source_location& location, std::string_view message);

template<typename... Args>
void write(const Context& context, Level level, Format<Args...> format, Args&&... args)
{
    if (!context.isEnabled(level)) {
        return;
    }
    deliver(context, level, format.location(), std::format(format.format(), std::forward<Args>(args)...));
}

} // namespace detail

/** @brief Log at Fatal under @p context. This does not terminate the process. */
template<typename... Args>
void fatal(const Context& context, detail::Format<Args...> format, Args&&... args)
{
    detail::write(context, Level::Fatal, format, std::forward<Args>(args)...);
}

/** @brief Log at Error under @p context. */
template<typename... Args>
void error(const Context& context, detail::Format<Args...> format, Args&&... args)
{
    detail::write(context, Level::Error, format, std::forward<Args>(args)...);
}

/** @brief Log at Warn under @p context. */
template<typename... Args>
void warn(const Context& context, detail::Format<Args...> format, Args&&... args)
{
    detail::write(context, Level::Warn, format, std::forward<Args>(args)...);
}

/** @brief Log at Info under @p context. */
template<typename... Args>
void info(const Context& context, detail::Format<Args...> format, Args&&... args)
{
    detail::write(context, Level::Info, format, std::forward<Args>(args)...);
}

/** @brief Log at Debug under @p context. */
template<typename... Args>
void debug(const Context& context, detail::Format<Args...> format, Args&&... args)
{
    detail::write(context, Level::Debug, format, std::forward<Args>(args)...);
}

/** @brief Log at Verbose under @p context. */
template<typename... Args>
void verbose(const Context& context, detail::Format<Args...> format, Args&&... args)
{
    detail::write(context, Level::Verbose, format, std::forward<Args>(args)...);
}

/** @brief Log at Fatal under the default log context. This does not terminate the process. */
template<typename... Args>
void fatal(detail::Format<Args...> format, Args&&... args)
{
    detail::write(defaultContext(), Level::Fatal, format, std::forward<Args>(args)...);
}

/** @brief Log at Error under the default log context. */
template<typename... Args>
void error(detail::Format<Args...> format, Args&&... args)
{
    detail::write(defaultContext(), Level::Error, format, std::forward<Args>(args)...);
}

/** @brief Log at Warn under the default log context. */
template<typename... Args>
void warn(detail::Format<Args...> format, Args&&... args)
{
    detail::write(defaultContext(), Level::Warn, format, std::forward<Args>(args)...);
}

/** @brief Log at Info under the default log context. */
template<typename... Args>
void info(detail::Format<Args...> format, Args&&... args)
{
    detail::write(defaultContext(), Level::Info, format, std::forward<Args>(args)...);
}

/** @brief Log at Debug under the default log context. */
template<typename... Args>
void debug(detail::Format<Args...> format, Args&&... args)
{
    detail::write(defaultContext(), Level::Debug, format, std::forward<Args>(args)...);
}

/** @brief Log at Verbose under the default log context. */
template<typename... Args>
void verbose(detail::Format<Args...> format, Args&&... args)
{
    detail::write(defaultContext(), Level::Verbose, format, std::forward<Args>(args)...);
}

} // namespace as::log
