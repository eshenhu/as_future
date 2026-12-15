// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/log.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>

namespace {

// NOLINTNEXTLINE(bugprone-throwing-static-initialization): constinit makes this a constant initialization.
AS_LOG_DEFINE_CONTEXT(spdlogTestContext, "SPDL", "spdlog backend test context");

class CountingSink final : public as::log::Sink
{
public:
    void write(const as::log::Context& /*context*/, as::log::Level /*level*/, const std::source_location& /*location*/,
               std::string_view /*message*/) override
    {
        m_count.fetch_add(1);
    }

    [[nodiscard]] int count() const
    {
        return m_count.load();
    }

private:
    std::atomic<int> m_count{0};
};

class SpdlogBackendTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        as::log::setSink(nullptr);
        spdlogTestContext.setLevel(as::log::Level::Verbose);
    }
};

void logAt(as::log::Level level)
{
    switch (level) {
    case as::log::Level::Fatal:
        as::log::fatal(spdlogTestContext, "the message");
        break;
    case as::log::Level::Error:
        as::log::error(spdlogTestContext, "the message");
        break;
    case as::log::Level::Warn:
        as::log::warn(spdlogTestContext, "the message");
        break;
    case as::log::Level::Info:
        as::log::info(spdlogTestContext, "the message");
        break;
    case as::log::Level::Debug:
        as::log::debug(spdlogTestContext, "the message");
        break;
    case as::log::Level::Verbose:
        as::log::verbose(spdlogTestContext, "the message");
        break;
    }
}

/// Logs one message at `level` through the default sink and returns what it wrote to stderr.
std::string captureDefaultSink(as::log::Level level)
{
    ::testing::internal::CaptureStderr();
    logAt(level);
    return ::testing::internal::GetCapturedStderr();
}

} // namespace

// AS-LG-009, AS-LG-014: this binary links //log:spdlog as its backend.
TEST_F(SpdlogBackendTest, Given_CustomSink_When_SetSinkWithNull_Then_TheDefaultSinkWritesToStderr)
{
    const auto custom = std::make_shared<CountingSink>();
    as::log::setSink(custom);
    as::log::info(spdlogTestContext, "to the custom sink");
    ASSERT_EQ(custom->count(), 1);

    ::testing::internal::CaptureStderr();
    as::log::setSink(nullptr);
    as::log::info(spdlogTestContext, "to the default sink {}", 42);
    const std::string output = ::testing::internal::GetCapturedStderr();

    EXPECT_EQ(custom->count(), 1);
    EXPECT_NE(output.find("[SPDL]"), std::string::npos) << output;
    EXPECT_NE(output.find("info"), std::string::npos) << output;
    EXPECT_NE(output.find("log_spdlog_test.cpp:"), std::string::npos) << output;
    EXPECT_NE(output.find("to the default sink 42"), std::string::npos) << output;
}

// AS-LG-009, AS-LG-001: every level reaches the sink under its own name.
TEST_F(SpdlogBackendTest, Given_EachLevel_When_Logging_Then_TheDefaultSinkWritesTheLevelName)
{
    EXPECT_NE(captureDefaultSink(as::log::Level::Fatal).find("critical"), std::string::npos);
    EXPECT_NE(captureDefaultSink(as::log::Level::Error).find("error"), std::string::npos);
    EXPECT_NE(captureDefaultSink(as::log::Level::Warn).find("warning"), std::string::npos);
    EXPECT_NE(captureDefaultSink(as::log::Level::Info).find("info"), std::string::npos);
    EXPECT_NE(captureDefaultSink(as::log::Level::Debug).find("debug"), std::string::npos);
    EXPECT_NE(captureDefaultSink(as::log::Level::Verbose).find("trace"), std::string::npos);
}

// AS-LG-009, AS-LG-004: the default sink also honours the filter of the context.
TEST_F(SpdlogBackendTest, Given_FilteredMessage_When_Logging_Then_NothingIsWrittenToStderr)
{
    spdlogTestContext.setLevel(as::log::Level::Warn);

    ::testing::internal::CaptureStderr();
    as::log::info(spdlogTestContext, "filtered out");
    const std::string output = ::testing::internal::GetCapturedStderr();

    EXPECT_TRUE(output.empty()) << output;
}

// AS-LG-015: flushing the default sink is allowed at any time and keeps it usable.
TEST_F(SpdlogBackendTest, Given_DefaultSink_When_Flushed_Then_LoggingStillWorks)
{
    as::log::flush();
    EXPECT_NE(captureDefaultSink(as::log::Level::Info).find("the message"), std::string::npos);
}
