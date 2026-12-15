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
AS_LOG_DEFINE_CONTEXT(stderrTestContext, "ERRT", "stderr backend test context");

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

} // namespace

// AS-LG-009, AS-LG-014: this binary links //log:stderr as its backend.
TEST(StderrBackend, Given_CustomSink_When_SetSinkWithNull_Then_TheDefaultSinkWritesToStderr)
{
    const auto custom = std::make_shared<CountingSink>();
    as::log::setSink(custom);
    as::log::info(stderrTestContext, "to the custom sink");
    ASSERT_EQ(custom->count(), 1);

    ::testing::internal::CaptureStderr();
    as::log::setSink(nullptr);
    as::log::info(stderrTestContext, "to the default sink");
    const std::string output = ::testing::internal::GetCapturedStderr();

    EXPECT_EQ(custom->count(), 1);
    EXPECT_NE(output.find("[ERRT] INFO "), std::string::npos) << output;
    EXPECT_NE(output.find("log_stderr_test.cpp:"), std::string::npos) << output;
    EXPECT_NE(output.find(": to the default sink\n"), std::string::npos) << output;
}

// AS-LG-009, AS-LG-004: the default sink also honours the filter of the context.
TEST(StderrBackend, Given_FilteredMessage_When_Logging_Then_NothingIsWrittenToStderr)
{
    as::log::setSink(nullptr);
    stderrTestContext.setLevel(as::log::Level::Warn);

    ::testing::internal::CaptureStderr();
    as::log::info(stderrTestContext, "filtered out");
    const std::string output = ::testing::internal::GetCapturedStderr();

    EXPECT_TRUE(output.empty()) << output;
}
