// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/detail/format.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <format>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

struct Captured
{
    std::source_location location;
    std::string message;
};

// Shaped like the log functions and assertions that will take the wrapper: the format string comes first and the
// arguments after it, so the caller's location is captured by the defaulted argument of the wrapper's constructor.
template<typename... Args>
Captured capture(as::detail::FormatString<std::type_identity_t<Args>...> format, Args&&... args)
{
    return {format.location(), std::format(format.format(), std::forward<Args>(args)...)};
}

} // namespace

// AS-AT-004, AS-LG-002
TEST(FormatString, Given_CallSite_When_Capturing_Then_LocationIsTheCallSite)
{
    const std::uint_least32_t expectedLine = std::source_location::current().line() + 1;
    const Captured captured = capture("no arguments");

    EXPECT_EQ(captured.location.line(), expectedLine);
    EXPECT_NE(std::string_view{captured.location.file_name()}.find("format_test.cpp"), std::string_view::npos);
    EXPECT_NE(std::string_view{captured.location.function_name()}.find("TestBody"), std::string_view::npos);
}

// AS-LG-002
TEST(FormatString, Given_Arguments_When_Formatting_Then_MessageIsFormattedWithStdFormat)
{
    const Captured captured = capture("{} + {} = {:03}", 1, "two", 3);

    EXPECT_EQ(captured.message, "1 + two = 003");
}

// AS-LG-002
TEST(FormatString, Given_LvalueAndRvalueArguments_When_Capturing_Then_BothAreFormatted)
{
    const std::string text = "lvalue";
    const Captured captured = capture("{} {}", text, std::string{"rvalue"});

    EXPECT_EQ(captured.message, "lvalue rvalue");
}
