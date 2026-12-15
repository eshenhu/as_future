// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/assert.h"

#include <gtest/gtest.h>

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// The release variant of this test (//test/unit:assert_release_test) defines AS_EXPECT_NDEBUG and is built with -DNDEBUG,
// to show that the termination survives a release build (AS-AT-001, AS-AT-006).
#if defined(AS_EXPECT_NDEBUG) && !defined(NDEBUG)
#error "assert_release_test must be compiled with -DNDEBUG"
#endif

namespace {

using as::log::Context;
using as::log::Level;

struct Record
{
    const Context* context;
    Level level;
    std::uint_least32_t line;
    std::string file;
    std::string message;
};

/// Keeps every message it receives.
class RecordingSink final : public as::log::Sink
{
public:
    void write(const Context& context, Level level, const std::source_location& location, std::string_view message) override
    {
        const std::scoped_lock lock{m_mutex};
        m_records.push_back(
            {.context = &context, .level = level, .line = location.line(), .file = location.file_name(), .message = std::string{message}});
    }

    [[nodiscard]] std::vector<Record> records() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_records;
    }

private:
    mutable std::mutex m_mutex;
    std::vector<Record> m_records;
};

/// Holds messages back until `flush()`, as a buffering sink does. Only a flushed message ever reaches stderr, so a death
/// test that sees the message in stderr has seen it flushed before the process terminated.
class BufferingSink final : public as::log::Sink
{
public:
    void write(const Context& context, Level level, const std::source_location& location, std::string_view message) override
    {
        const std::scoped_lock lock{m_mutex};
        m_buffer += std::string{"["} + std::string{context.id()} + "] " + std::string{as::log::toString(level)} + " " +
                    location.file_name() + ":" + std::to_string(location.line()) + ": " + std::string{message} + "\n";
    }

    void flush() override
    {
        const std::scoped_lock lock{m_mutex};
        std::ignore = std::fwrite(m_buffer.data(), 1, m_buffer.size(), stderr);
        m_buffer.clear();
    }

private:
    std::mutex m_mutex;
    std::string m_buffer;
};

class AssertTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // Re-execute the test binary for each death test, so the child does not inherit threads or locks.
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        m_sink = std::make_shared<RecordingSink>();
        as::log::setSink(m_sink);
        as::log::libraryContext().setLevel(Level::Info);
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
    }

    std::shared_ptr<RecordingSink> m_sink;
};

using AssertDeathTest = AssertTest;

void installBufferingSink()
{
    as::log::setSink(std::make_shared<BufferingSink>());
}

} // namespace

// AS-AT-001
TEST_F(AssertTest, Given_TrueCondition_When_AssertThat_Then_NothingIsLoggedAndTheProcessContinues)
{
    as::assertThat(true, "never shown {}", 1);

    EXPECT_TRUE(m_sink->records().empty());
}

// AS-AT-001
TEST_F(AssertDeathTest, Given_FalseCondition_When_AssertThat_Then_ProcessAbortsAfterLoggingTheFormattedMessage)
{
    EXPECT_EXIT(
        {
            installBufferingSink();
            as::assertThat(1 + 1 == 3, "arithmetic broke: {} != {}", 2, 3);
        },
        ::testing::KilledBySignal(SIGABRT), R"(\[ASFT\] FATAL .*assert_test\.cpp:[0-9]+: arithmetic broke: 2 != 3)");
}

// AS-AT-002
TEST_F(AssertDeathTest, Given_AnyCall_When_Fail_Then_ProcessAbortsAfterLoggingTheFormattedMessage)
{
    EXPECT_EXIT(
        {
            installBufferingSink();
            as::fail("unreachable state {}", 42);
        },
        ::testing::KilledBySignal(SIGABRT), R"(\[ASFT\] FATAL .*assert_test\.cpp:[0-9]+: unreachable state 42)");
}

// AS-AT-001, AS-AT-002: the filter of a log context can never hold back a Fatal message.
TEST_F(AssertDeathTest, Given_LibraryContextAtFatal_When_Fail_Then_TheMessageIsStillLogged)
{
    EXPECT_EXIT(
        {
            installBufferingSink();
            as::log::libraryContext().setLevel(Level::Fatal);
            as::fail("still visible");
        },
        ::testing::KilledBySignal(SIGABRT), "still visible");
}

// AS-AT-008
TEST_F(AssertDeathTest, Given_BufferingSink_When_AssertThatFails_Then_TheMessageIsFlushedBeforeTheProcessTerminates)
{
    EXPECT_EXIT(
        {
            installBufferingSink();
            as::assertThat(false, "flushed first");
        },
        ::testing::KilledBySignal(SIGABRT), "flushed first");
}

// AS-AT-008
TEST_F(AssertDeathTest, Given_BufferingSink_When_Fail_Then_TheMessageIsFlushedBeforeTheProcessTerminates)
{
    EXPECT_EXIT(
        {
            installBufferingSink();
            as::fail("flushed first");
        },
        ::testing::KilledBySignal(SIGABRT), "flushed first");
}

// AS-AT-003
TEST_F(AssertTest, Given_TrueCondition_When_Check_Then_ReturnsTrueAndLogsNothing)
{
    const bool actual = as::check(true, "never shown {}", 1);

    EXPECT_TRUE(actual);
    EXPECT_TRUE(m_sink->records().empty());
}

// AS-AT-003
TEST_F(AssertTest, Given_FalseCondition_When_Check_Then_ReturnsFalseAndLogsAnErrorUnderTheLibraryContext)
{
    const bool actual = as::check(false, "recoverable: {}", "disk full");

    EXPECT_FALSE(actual);
    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).level, Level::Error);
    EXPECT_EQ(records.at(0).context, &as::log::libraryContext());
    EXPECT_EQ(records.at(0).message, "recoverable: disk full");
}

// AS-AT-004
TEST_F(AssertTest, Given_Check_When_ConditionIsFalse_Then_TheLoggedLocationIsTheCallSite)
{
    const std::uint_least32_t expectedLine = std::source_location::current().line() + 1;
    std::ignore = as::check(false, "where");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).line, expectedLine);
    EXPECT_NE(records.at(0).file.find("assert_test.cpp"), std::string::npos);
}

namespace {
// The line of the `assertThat` call in `callAssertThatAtKnownLine()` is three lines below the constant.
constexpr std::uint_least32_t knownAssertThatLine = std::source_location::current().line() + 3;
void callAssertThatAtKnownLine()
{
    as::assertThat(false, "where");
}

} // namespace

// AS-AT-004: the death tests above already match `assert_test.cpp:<line>`, so the location of assertThat and fail is
// the call site and not a line inside as/assert.h. This one pins the line number as well.
TEST_F(AssertDeathTest, Given_FailingAssertThat_When_Logging_Then_TheLoggedLineIsTheCallSite)
{
    EXPECT_EXIT(
        {
            installBufferingSink();
            callAssertThatAtKnownLine();
        },
        ::testing::KilledBySignal(SIGABRT), "assert_test\\.cpp:" + std::to_string(knownAssertThatLine) + ": where");
}

// AS-AT-006: a false condition aborts whatever the library context's filter, the sink or the build type is. The release
// variant of this binary runs the same tests with -DNDEBUG.
TEST_F(AssertDeathTest, Given_NullSink_When_AssertThatFails_Then_ProcessStillAborts)
{
    EXPECT_EXIT(
        {
            as::log::setSink(nullptr);
            as::assertThat(false, "no sink needed");
        },
        ::testing::KilledBySignal(SIGABRT), "");
}
