// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/options.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

using as::OptionError;
using as::Options;

/// Owns the argument strings, because `parse` takes `argv` style pointers.
as::Expected<void, as::ParseError> parseArgs(Options& options, std::vector<std::string> args)
{
    args.insert(args.begin(), "program");
    std::vector<const char*> argv;
    argv.reserve(args.size());
    for (const std::string& arg : args) {
        argv.push_back(arg.c_str());
    }
    return options.parse(static_cast<int>(argv.size()), argv.data());
}

class OptionsDeathTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
    }
};

} // namespace

// AS-OP-001
TEST(OptionsTest, Given_EverySupportedType_When_Declared_Then_ItParsesAndReadsBack)
{
    Options options;
    options.add<bool>("flag", "a flag");
    options.add<int>("count", "an int");
    options.add<std::int64_t>("big", "an int64");
    options.add<double>("ratio", "a double");
    options.add<std::string>("name", "a string");
    options.add<std::vector<std::string>>("item", "strings");

    const auto parsed =
        parseArgs(options, {"--flag", "--count", "-7", "--big", "5000000000", "--ratio", "2.5", "--name", "abc", "--item", "x"});

    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(options.value<bool>("flag").value(), true);
    EXPECT_EQ(options.value<int>("count").value(), -7);
    EXPECT_EQ(options.value<std::int64_t>("big").value(), std::int64_t{5000000000});
    EXPECT_DOUBLE_EQ(options.value<double>("ratio").value(), 2.5);
    EXPECT_EQ(options.value<std::string>("name").value(), "abc");
    EXPECT_EQ(options.value<std::vector<std::string>>("item").value(), std::vector<std::string>{"x"});
}

// AS-OP-001: the unsupported types are rejected at compile time. test/compile_fail/options compiles the calls.
TEST(OptionsTest, Given_UnsupportedTypes_When_CheckedByTheConcept_Then_TheyAreRejected)
{
    static_assert(as::OptionType<bool>);
    static_assert(as::OptionType<std::vector<std::string>>);
    static_assert(!as::OptionType<long double>);
    static_assert(!as::OptionType<float>);
    static_assert(!as::OptionType<unsigned>);
    static_assert(!as::OptionType<std::vector<int>>);
    static_assert(!as::OptionType<const char*>);
    SUCCEED();
}

// AS-OP-002
TEST(OptionsTest, Given_LongCommaShortName_When_ParsedWithEitherForm_Then_ValueIsSet)
{
    Options options;
    options.add<int>("count,c", "an int");

    ASSERT_TRUE(parseArgs(options, {"-c", "3"}).has_value());
    EXPECT_EQ(options.value<int>("count").value(), 3);

    Options other;
    other.add<int>("count,c", "an int");
    ASSERT_TRUE(parseArgs(other, {"--count=4"}).has_value());
    EXPECT_EQ(other.value<int>("count").value(), 4);
}

// AS-OP-002
TEST(OptionsTest, Given_BoolOption_When_ParsedWithoutAValue_Then_ItIsAFlagAndRejectsAValue)
{
    Options options;
    options.add<bool>("loud,l", "flag");
    options.add<std::string>("name", "a string");

    ASSERT_TRUE(parseArgs(options, {"-l", "--name", "n"}).has_value());
    EXPECT_TRUE(options.value<bool>("loud").value());
    EXPECT_EQ(options.value<std::string>("name").value(), "n");

    Options strict;
    strict.add<bool>("loud", "flag");
    EXPECT_FALSE(parseArgs(strict, {"--loud=yes"}).has_value());
}

// AS-OP-002
TEST(OptionsTest, Given_StringListOption_When_RepeatedAndMultiValued_Then_AllValuesAreKeptInOrder)
{
    Options options;
    options.add<std::vector<std::string>>("item,i", "strings");

    ASSERT_TRUE(parseArgs(options, {"--item", "a", "b", "-i", "c"}).has_value());

    EXPECT_EQ(options.value<std::vector<std::string>>("item").value(), (std::vector<std::string>{"a", "b", "c"}));
}

// AS-OP-002
TEST(OptionsTest, Given_BadValueOrUnknownOption_When_Parsed_Then_AnErrorWithAMessageIsReturnedNotThrown)
{
    Options options;
    options.add<int>("count", "an int");

    const auto badValue = parseArgs(options, {"--count", "abc"});
    ASSERT_FALSE(badValue.has_value());
    EXPECT_FALSE(badValue.error().message.empty());

    const auto unknown = parseArgs(options, {"--nope"});
    ASSERT_FALSE(unknown.has_value());
    EXPECT_NE(unknown.error().message.find("nope"), std::string::npos);

    const auto missing = parseArgs(options, {"--count"});
    EXPECT_FALSE(missing.has_value());
}

// AS-OP-003
TEST_F(OptionsDeathTest, Given_ADeclaredName_When_DeclaredAgain_Then_ContractViolation)
{
    Options options;
    options.add<int>("count", "an int");

    EXPECT_DEATH(options.add<std::string>("count", "again"), "count");
}

// AS-OP-003
TEST_F(OptionsDeathTest, Given_ADeclaredShortLetter_When_AnotherNameUsesIt_Then_ContractViolation)
{
    Options options;
    options.add<int>("count,c", "an int");

    EXPECT_DEATH(options.add<int>("copies,c", "other"), "copies");
}

// AS-OP-003
TEST_F(OptionsDeathTest, Given_FrozenOptions_When_Declaring_Then_ContractViolation)
{
    Options options;
    options.add<int>("count", "an int");
    options.freeze();

    EXPECT_DEATH(options.add<int>("late", "too late"), "late");
}

// AS-OP-002 and AS-OP-003: a name that does not have the form "long" or "long,s" is a contract violation.
TEST_F(OptionsDeathTest, Given_MalformedName_When_Declared_Then_ContractViolation)
{
    Options options;

    EXPECT_DEATH(options.add<int>("", "empty"), "name");
    EXPECT_DEATH(options.add<int>("long,", "no short"), "name");
    EXPECT_DEATH(options.add<int>("long,ab", "long short"), "name");
    EXPECT_DEATH(options.add<int>("long,1", "digit short"), "name");
}

// AS-OP-003
TEST(OptionsTest, Given_FrozenOptions_When_ParsingAndReading_Then_ThatStillWorks)
{
    Options options;
    options.add<int>("count", "an int");
    options.freeze();

    ASSERT_TRUE(parseArgs(options, {"--count", "9"}).has_value());
    EXPECT_EQ(options.value<int>("count").value(), 9);
}

// AS-OP-004
TEST(OptionsTest, Given_SomeOptionsOnTheCommandLine_When_IsSpecified_Then_OnlyThoseAreTrue)
{
    Options options;
    options.add<int>("count", "an int");
    options.add<std::string>("name", "a string");
    ASSERT_TRUE(parseArgs(options, {"--count", "1"}).has_value());

    EXPECT_TRUE(options.isSpecified("count"));
    EXPECT_FALSE(options.isSpecified("name"));
    EXPECT_FALSE(options.isSpecified("never-declared"));
}

// AS-OP-004
TEST(OptionsTest, Given_NothingParsedYet_When_IsSpecified_Then_False)
{
    Options options;
    options.add<int>("count", "an int");

    EXPECT_FALSE(options.isSpecified("count"));
}

// AS-OP-004
TEST(OptionsTest, Given_ShortFormOnTheCommandLine_When_IsSpecifiedByLongName_Then_True)
{
    Options options;
    options.add<int>("count,c", "an int");
    ASSERT_TRUE(parseArgs(options, {"-c", "1"}).has_value());

    EXPECT_TRUE(options.isSpecified("count"));
}

// AS-OP-005
TEST(OptionsTest, Given_UndeclaredNotSpecifiedOrWrongType_When_ReadingValue_Then_TheMatchingErrorIsReturned)
{
    Options options;
    options.add<int>("count", "an int");
    options.add<std::string>("name", "a string");
    ASSERT_TRUE(parseArgs(options, {"--count", "1"}).has_value());

    const auto undeclared = options.value<int>("never-declared");
    ASSERT_FALSE(undeclared.has_value());
    EXPECT_EQ(undeclared.error(), OptionError::NotDeclared);

    const auto notSpecified = options.value<std::string>("name");
    ASSERT_FALSE(notSpecified.has_value());
    EXPECT_EQ(notSpecified.error(), OptionError::NotSpecified);

    const auto wrongType = options.value<std::string>("count");
    ASSERT_FALSE(wrongType.has_value());
    EXPECT_EQ(wrongType.error(), OptionError::WrongType);

    // A type mismatch is reported even when the option was not specified.
    const auto wrongTypeUnspecified = options.value<int>("name");
    ASSERT_FALSE(wrongTypeUnspecified.has_value());
    EXPECT_EQ(wrongTypeUnspecified.error(), OptionError::WrongType);
}

// AS-OP-005
TEST(OptionsTest, Given_IntAndInt64Options_When_ReadingWithTheOtherType_Then_WrongType)
{
    Options options;
    options.add<int>("small", "an int");
    options.add<std::int64_t>("big", "an int64");
    ASSERT_TRUE(parseArgs(options, {"--small", "1", "--big", "2"}).has_value());

    EXPECT_EQ(options.value<std::int64_t>("small").error(), OptionError::WrongType);
    EXPECT_EQ(options.value<int>("big").error(), OptionError::WrongType);
}

// AS-OP-005
TEST(OptionsTest, Given_ANotSpecifiedOption_When_ReadingWithFallback_Then_FallbackIsReturned)
{
    Options options;
    options.add<int>("count", "an int");
    options.add<std::string>("name", "a string");
    ASSERT_TRUE(parseArgs(options, {"--name", "given"}).has_value());

    EXPECT_EQ(options.value<int>("count", 42), 42);
    EXPECT_EQ(options.value<std::string>("name", "fallback"), "given");
    EXPECT_EQ(options.value<int>("never-declared", 7), 7);
    EXPECT_EQ(options.value<int>("name", 8), 8);
}

// AS-OP-005
TEST(OptionsTest, Given_ParsedTwice_When_ReadingValues_Then_OnlyTheLastParseCounts)
{
    Options options;
    options.add<int>("count", "an int");
    options.add<int>("other", "an int");
    ASSERT_TRUE(parseArgs(options, {"--count", "1"}).has_value());
    ASSERT_TRUE(parseArgs(options, {"--other", "2"}).has_value());

    EXPECT_FALSE(options.isSpecified("count"));
    EXPECT_EQ(options.value<int>("other").value(), 2);
}

TEST(OptionsTest, Given_DeclaredOptions_When_PrintingHelp_Then_EachNameAndHelpTextIsListed)
{
    Options options;
    options.add<int>("count,c", "how many things");
    options.add<bool>("verbose", "talk more");

    std::ostringstream out;
    options.printHelp(out);

    const std::string text = out.str();
    EXPECT_NE(text.find("--count"), std::string::npos);
    EXPECT_NE(text.find("-c"), std::string::npos);
    EXPECT_NE(text.find("how many things"), std::string::npos);
    EXPECT_NE(text.find("--verbose"), std::string::npos);
    EXPECT_NE(text.find("talk more"), std::string::npos);
}
