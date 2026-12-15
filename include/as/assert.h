// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/log.h"

#include <cstdlib>
#include <utility>

/**
 * @file
 * @brief Contract checks.
 *
 * @c assertThat and @c fail report a contract violation. In this library, a contract violation aborts in every build.
 * They log the message at level Fatal under the library log context, flush the sink and terminate the process with
 * @c std::abort(). There is no macro, build flag or runtime setting that turns the termination off. @c check is for
 * recoverable problems: it logs at level Error and returns, so the caller can carry on.
 *
 * The format string is checked against the arguments at compile time, and the logged location is the one of the call.
 */
namespace as {

/**
 * @brief Log the formatted message at Fatal, flush the sink and terminate the process.
 *
 * In this library, a contract violation aborts in every build.
 *
 * @param format The format string, checked against @p args at compile time.
 * @param args The values for @p format.
 */
template<typename... Args>
[[noreturn]] void fail(log::detail::Format<Args...> format, Args&&... args)
{
    log::detail::write(log::libraryContext(), log::Level::Fatal, format, std::forward<Args>(args)...);
    log::flush();
    std::abort();
}

/**
 * @brief Do nothing when @p condition is true, otherwise behave like fail().
 *
 * A false @p condition is a contract violation.
 *
 * @param condition The condition that must hold.
 * @param format The format string, checked against @p args at compile time.
 * @param args The values for @p format.
 */
template<typename... Args>
void assertThat(bool condition, log::detail::Format<Args...> format, Args&&... args)
{
    if (condition) [[likely]] {
        return;
    }
    fail(format, std::forward<Args>(args)...);
}

/**
 * @brief Return @p condition, and log at Error when it is false.
 *
 * This never terminates.
 *
 * @param condition The condition to report.
 * @param format The format string, checked against @p args at compile time.
 * @param args The values for @p format.
 * @return @p condition.
 */
template<typename... Args>
bool check(bool condition, log::detail::Format<Args...> format, Args&&... args)
{
    if (!condition) [[unlikely]] {
        log::detail::write(log::libraryContext(), log::Level::Error, format, std::forward<Args>(args)...);
    }
    return condition;
}

} // namespace as
