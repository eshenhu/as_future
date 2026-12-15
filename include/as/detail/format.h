// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <concepts>
#include <format>
#include <source_location>
#include <string_view>

namespace as::detail {

/// A format string that is checked against its arguments at compile time and remembers where it was written.
///
/// It is meant as the first parameter of a variadic function, so the caller's source location is captured by the
/// defaulted argument of the constructor:
///
/// @code
/// template <typename... Args>
/// void info(FormatString<std::type_identity_t<Args>...> format, Args&&... args);
/// @endcode
///
/// `type_identity_t` keeps `Args` deduced from the arguments alone. A format string that is invalid for `Args...` does
/// not compile, because the conversion to `std::format_string<Args...>` is evaluated at compile time.
template<typename... Args>
class FormatString
{
public:
    template<typename String>
        requires std::convertible_to<const String&, std::string_view>
    consteval FormatString(const String& format, std::source_location location = std::source_location::current()) noexcept
        : m_format{format}
        , m_location{location}
    {}

    [[nodiscard]] constexpr std::format_string<Args...> format() const noexcept
    {
        return m_format;
    }

    [[nodiscard]] constexpr const std::source_location& location() const noexcept
    {
        return m_location;
    }

private:
    std::format_string<Args...> m_format;
    std::source_location m_location;
};

} // namespace as::detail
