// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/detail/builtin_options.h"
#include "as/app/exit_code.h"
#include "as/app/options.h"
#include "as/log/context.h"
#include "as/log/level.h"
#include "as/log/log.h"

#include <gtest/gtest.h>

#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using as::ExitCode;
using as::Options;
using as::detail::BuiltinContext;
using as::detail::processBuiltinOptions;
using as::log::Level;

/// The step runs before any runtime: these tests have no runtime, executor or `as::testing::Test` fixture, so a started
/// runtime or executor would be a failure of the step itself (AS-AP-005). They only restore the default log level.
class BuiltinOptionsTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_savedLevel = as::log::defaultContext().level();
        as::log::defaultContext().setLevel(Level::Info);
    }

    void TearDown() override
    {
        as::log::defaultContext().setLevel(m_savedLevel);
    }

    /// Runs the step on `m_options` with `args` (without the program name) and the fake environment `m_env`.
    std::optional<int> run(std::vector<std::string> args)
    {
        args.insert(args.begin(), "program");
        std::vector<const char*> argv;
        argv.reserve(args.size());
        for (const std::string& arg : args) {
            argv.push_back(arg.c_str());
        }
        const BuiltinContext context{
            .version = "demo 1.2.3",
            .description = "A demo program.",
            .env = [this](std::string_view name) -> std::optional<std::string> {
                const auto found = m_env.find(std::string{name});
                return found == m_env.end() ? std::nullopt : std::optional<std::string>{found->second};
            },
            .out = m_out,
            .err = m_err,
        };
        return processBuiltinOptions(m_options, static_cast<int>(argv.size()), argv.data(), context);
    }

    Options m_options;
    std::map<std::string, std::string> m_env;
    std::ostringstream m_out;
    std::ostringstream m_err;
    Level m_savedLevel = Level::Info;
};

using BuiltinOptionsDeathTest = BuiltinOptionsTest;

// AS-AP-005: no built-in action means run() goes on.
TEST_F(BuiltinOptionsTest, Given_NoBuiltinAction_When_TheStepRuns_Then_ItContinues)
{
    EXPECT_EQ(run({}), std::nullopt);
    EXPECT_TRUE(m_out.str().empty());
    EXPECT_TRUE(m_err.str().empty());
    EXPECT_EQ(as::log::defaultContext().level(), Level::Info);
}

// AS-AP-006
TEST_F(BuiltinOptionsTest, Given_Help_When_TheStepRuns_Then_UsageGoesToStdoutAndItSucceeds)
{
    m_options.add<int>("count,c", "how many copies");
    EXPECT_EQ(run({"--help"}), ExitCode::Success);
    EXPECT_NE(m_out.str().find("A demo program."), std::string::npos);
    EXPECT_NE(m_out.str().find("--count"), std::string::npos);
    EXPECT_NE(m_out.str().find("how many copies"), std::string::npos);
    EXPECT_NE(m_out.str().find("--log-level"), std::string::npos);
    EXPECT_NE(m_out.str().find("--version"), std::string::npos);
    EXPECT_TRUE(m_err.str().empty());
}

// AS-AP-006
TEST_F(BuiltinOptionsTest, Given_ShortHelp_When_TheStepRuns_Then_ItMatchesHelp)
{
    EXPECT_EQ(run({"-h"}), ExitCode::Success);
    EXPECT_NE(m_out.str().find("--help"), std::string::npos);
    EXPECT_TRUE(m_err.str().empty());
}

// AS-AP-007
TEST_F(BuiltinOptionsTest, Given_Version_When_TheStepRuns_Then_TheVersionTextIsPrintedAndItSucceeds)
{
    EXPECT_EQ(run({"--version"}), ExitCode::Success);
    EXPECT_EQ(m_out.str(), "demo 1.2.3\n");
    EXPECT_TRUE(m_err.str().empty());
}

// AS-AP-007
TEST_F(BuiltinOptionsTest, Given_ShortVersion_When_TheStepRuns_Then_ItMatchesVersion)
{
    EXPECT_EQ(run({"-v"}), ExitCode::Success);
    EXPECT_EQ(m_out.str(), "demo 1.2.3\n");
}

// AS-AP-008
TEST_F(BuiltinOptionsTest, Given_LogLevelOption_When_TheStepRuns_Then_TheDefaultContextLevelIsSet)
{
    const std::map<std::string, Level> levels = {
        {"verbose", Level::Verbose}, {"debug", Level::Debug}, {"info", Level::Info},
        {"warn", Level::Warn},       {"error", Level::Error}, {"fatal", Level::Fatal},
    };
    for (const auto& [text, level] : levels) {
        Options options;
        std::ostringstream out;
        std::ostringstream err;
        const std::vector<const char*> argv = {"program", "--log-level", text.c_str()};
        const BuiltinContext context{
            .version = "",
            .description = "",
            .env = [](std::string_view) { return std::nullopt; },
            .out = out,
            .err = err,
        };
        as::log::defaultContext().setLevel(level == Level::Fatal ? Level::Info : Level::Fatal);
        EXPECT_EQ(processBuiltinOptions(options, static_cast<int>(argv.size()), argv.data(), context), std::nullopt) << text;
        EXPECT_EQ(as::log::defaultContext().level(), level) << text;
    }
}

// AS-AP-008
TEST_F(BuiltinOptionsTest, Given_MixedCaseLogLevel_When_TheStepRuns_Then_TheLevelIsAccepted)
{
    EXPECT_EQ(run({"--log-level", "WaRn"}), std::nullopt);
    EXPECT_EQ(as::log::defaultContext().level(), Level::Warn);
}

// AS-AP-008
TEST_F(BuiltinOptionsTest, Given_EnvironmentAndOption_When_TheStepRuns_Then_TheEnvironmentLevelWins)
{
    m_env["AS_LOG_LEVEL"] = "debug";
    EXPECT_EQ(run({"--log-level", "error"}), std::nullopt);
    EXPECT_EQ(as::log::defaultContext().level(), Level::Debug);
}

// AS-AP-008
TEST_F(BuiltinOptionsTest, Given_EnvironmentLevelOnly_When_TheStepRuns_Then_TheLevelIsSet)
{
    m_env["AS_LOG_LEVEL"] = "ERROR";
    EXPECT_EQ(run({}), std::nullopt);
    EXPECT_EQ(as::log::defaultContext().level(), Level::Error);
}

// AS-AP-008
TEST_F(BuiltinOptionsTest, Given_InvalidLogLevelOption_When_TheStepRuns_Then_ItFailsWithAMessageOnStderr)
{
    EXPECT_EQ(run({"--log-level", "loud"}), ExitCode::Failure);
    EXPECT_NE(m_err.str().find("loud"), std::string::npos);
    EXPECT_TRUE(m_out.str().empty());
    EXPECT_EQ(as::log::defaultContext().level(), Level::Info);
}

// AS-AP-008
TEST_F(BuiltinOptionsTest, Given_InvalidEnvironmentLevel_When_TheStepRuns_Then_ItFailsEvenWithAValidOption)
{
    m_env["AS_LOG_LEVEL"] = "loud";
    EXPECT_EQ(run({"--log-level", "warn"}), ExitCode::Failure);
    EXPECT_NE(m_err.str().find("AS_LOG_LEVEL"), std::string::npos);
    EXPECT_NE(m_err.str().find("loud"), std::string::npos);
    EXPECT_EQ(as::log::defaultContext().level(), Level::Info);
}

// AS-AP-009
TEST_F(BuiltinOptionsTest, Given_UnknownOption_When_TheStepRuns_Then_MessageAndUsageGoToStderr)
{
    m_options.add<int>("count,c", "how many copies");
    EXPECT_EQ(run({"--bogus"}), ExitCode::Failure);
    EXPECT_NE(m_err.str().find("bogus"), std::string::npos);
    EXPECT_NE(m_err.str().find("--count"), std::string::npos);
    EXPECT_TRUE(m_out.str().empty());
}

// AS-AP-009
TEST_F(BuiltinOptionsTest, Given_MalformedValue_When_TheStepRuns_Then_ItFails)
{
    m_options.add<int>("count,c", "how many copies");
    EXPECT_EQ(run({"--count", "many"}), ExitCode::Failure);
    EXPECT_FALSE(m_err.str().empty());
    EXPECT_TRUE(m_out.str().empty());
}

// AS-AP-009
TEST_F(BuiltinOptionsTest, Given_MissingLogLevelValue_When_TheStepRuns_Then_ItFails)
{
    EXPECT_EQ(run({"--log-level"}), ExitCode::Failure);
    EXPECT_FALSE(m_err.str().empty());
}

// AS-AP-006 and AS-AP-009: a command line that does not parse fails before help would be printed.
TEST_F(BuiltinOptionsTest, Given_HelpAndUnknownOption_When_TheStepRuns_Then_TheParseErrorWins)
{
    EXPECT_EQ(run({"--help", "--bogus"}), ExitCode::Failure);
    EXPECT_TRUE(m_out.str().empty());
}

// AS-AP-008: the help and version requests end the step before the level is looked at.
TEST_F(BuiltinOptionsTest, Given_HelpAndInvalidEnvironmentLevel_When_TheStepRuns_Then_HelpSucceeds)
{
    m_env["AS_LOG_LEVEL"] = "loud";
    EXPECT_EQ(run({"--help"}), ExitCode::Success);
}

// AS-AP-005: the user's options are parsed and readable after the step continues.
TEST_F(BuiltinOptionsTest, Given_UserOptions_When_TheStepContinues_Then_TheyAreReadable)
{
    m_options.add<int>("count,c", "how many copies");
    m_options.add<bool>("fast", "go fast");
    EXPECT_EQ(run({"-c", "3", "--log-level", "warn"}), std::nullopt);
    EXPECT_TRUE(m_options.isSpecified("count"));
    EXPECT_EQ(m_options.value<int>("count", 0), 3);
    EXPECT_FALSE(m_options.isSpecified("fast"));
    EXPECT_EQ(m_options.value<std::string>("log-level", ""), "warn");
}

// AS-OP-003
TEST_F(BuiltinOptionsDeathTest, Given_ReservedLongName_When_Declared_Then_ItIsAContractViolation)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(m_options.add<bool>("help", "mine"), "help");
    EXPECT_DEATH(m_options.add<bool>("version", "mine"), "version");
    EXPECT_DEATH(m_options.add<std::string>("log-level", "mine"), "log-level");
}

// AS-OP-003
TEST_F(BuiltinOptionsDeathTest, Given_ReservedShortLetter_When_Declared_Then_ItIsAContractViolation)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(m_options.add<bool>("hello,h", "mine"), "hello");
    EXPECT_DEATH(m_options.add<bool>("verbose,v", "mine"), "verbose");
}

} // namespace
