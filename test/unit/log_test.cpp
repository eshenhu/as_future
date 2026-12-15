// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/log.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// The one definition of a log context for this test binary. The test below declares it again with AS_LOG_USE_CONTEXT.
// NOLINTNEXTLINE(bugprone-throwing-static-initialization, misc-use-internal-linkage): constinit; AS_LOG_USE_CONTEXT needs linkage.
AS_LOG_DEFINE_CONTEXT(testContext, "TEST", "unit test context");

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

/// Keeps every message it receives. Thread-safe, as a sink has to be.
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

    [[nodiscard]] std::size_t size() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_records.size();
    }

private:
    mutable std::mutex m_mutex;
    std::vector<Record> m_records;
};

/// Counts how often it is flushed.
class FlushCountingSink final : public as::log::Sink
{
public:
    void write(const Context& /*context*/, Level /*level*/, const std::source_location& /*location*/, std::string_view /*message*/) override
    {}

    void flush() override
    {
        m_flushCount.fetch_add(1);
    }

    [[nodiscard]] int flushCount() const
    {
        return m_flushCount.load();
    }

private:
    std::atomic<int> m_flushCount{0};
};

/// Counts how often it is formatted, to show that a filtered message is never formatted.
struct CountedFormat
{
    int* counter;
};

} // namespace

template<>
struct std::formatter<CountedFormat> : std::formatter<std::string_view>
{
    auto format(const CountedFormat& value, std::format_context& context) const
    {
        ++*value.counter;
        return std::formatter<std::string_view>::format("counted", context);
    }
};

namespace {

constexpr std::array<Level, 6> allLevels = {Level::Fatal, Level::Error, Level::Warn, Level::Info, Level::Debug, Level::Verbose};

/// Installs a recording sink for the test and puts the shared log contexts back to their defaults.
class LogTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_sink = std::make_shared<RecordingSink>();
        as::log::setSink(m_sink);
        testContext.setLevel(Level::Info);
        as::log::defaultContext().setLevel(Level::Info);
        as::log::libraryContext().setLevel(Level::Info);
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
    }

    std::shared_ptr<RecordingSink> m_sink;
};

} // namespace

// AS-LG-001
TEST(LogLevel, Given_Levels_When_Compared_Then_FatalIsMostSevereAndVerboseIsLeastSevere)
{
    static_assert(Level::Fatal < Level::Error);
    static_assert(Level::Error < Level::Warn);
    static_assert(Level::Warn < Level::Info);
    static_assert(Level::Info < Level::Debug);
    static_assert(Level::Debug < Level::Verbose);
    EXPECT_EQ(allLevels.size(), 6U);
}

// AS-LG-001
TEST(LogLevel, Given_Level_When_ConvertedToString_Then_ItsUpperCaseNameIsReturned)
{
    EXPECT_EQ(as::log::toString(Level::Fatal), "FATAL");
    EXPECT_EQ(as::log::toString(Level::Error), "ERROR");
    EXPECT_EQ(as::log::toString(Level::Warn), "WARN");
    EXPECT_EQ(as::log::toString(Level::Info), "INFO");
    EXPECT_EQ(as::log::toString(Level::Debug), "DEBUG");
    EXPECT_EQ(as::log::toString(Level::Verbose), "VERBOSE");
}

// AS-LG-002
TEST_F(LogTest, Given_EachLogFunction_When_Logging_Then_SinkReceivesItsLevelAndTheFormattedMessage)
{
    testContext.setLevel(Level::Verbose);

    as::log::fatal(testContext, "value {}", 7);
    as::log::error(testContext, "value {}", 7);
    as::log::warn(testContext, "value {}", 7);
    as::log::info(testContext, "value {}", 7);
    as::log::debug(testContext, "value {}", 7);
    as::log::verbose(testContext, "value {}", 7);

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), allLevels.size());
    for (std::size_t i = 0; i < allLevels.size(); ++i) {
        EXPECT_EQ(records.at(i).level, allLevels.at(i));
        EXPECT_EQ(records.at(i).message, "value 7");
    }
}

// AS-LG-002, AS-LG-005
TEST_F(LogTest, Given_LogCall_When_Logging_Then_SinkReceivesTheLocationOfTheCall)
{
    const std::uint_least32_t expectedLine = std::source_location::current().line() + 1;
    as::log::info(testContext, "where");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).line, expectedLine);
    EXPECT_NE(records.at(0).file.find("log_test.cpp"), std::string::npos);
}

// AS-LG-003, AS-LG-005
TEST_F(LogTest, Given_ContextDefinedElsewhere_When_DeclaredAndUsed_Then_SinkReceivesThatContext)
{
    AS_LOG_USE_CONTEXT(testContext); // NOLINT(misc-const-correctness): the macro declares the context.
    as::log::info(testContext, "hello");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).context, &testContext);
    EXPECT_EQ(records.at(0).context->id(), "TEST");
    EXPECT_EQ(records.at(0).context->description(), "unit test context");
}

// AS-LG-004
TEST_F(LogTest, Given_FilterLevel_When_LoggingAllLevels_Then_OnlyMessagesAtOrAboveTheFilterAreDelivered)
{
    testContext.setLevel(Level::Warn);

    as::log::fatal(testContext, "fatal");
    as::log::error(testContext, "error");
    as::log::warn(testContext, "warn");
    as::log::info(testContext, "info");
    as::log::debug(testContext, "debug");
    as::log::verbose(testContext, "verbose");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 3U);
    EXPECT_EQ(records.at(0).message, "fatal");
    EXPECT_EQ(records.at(1).message, "error");
    EXPECT_EQ(records.at(2).message, "warn");
}

// AS-LG-004
TEST_F(LogTest, Given_TwoContexts_When_OneFilterIsRaised_Then_TheOtherIsUnaffected)
{
    Context other{"OTHR", "other"};
    other.setLevel(Level::Verbose);
    testContext.setLevel(Level::Error);

    as::log::debug(testContext, "dropped");
    as::log::debug(other, "kept");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).message, "kept");
}

// AS-LG-004
TEST_F(LogTest, Given_FilteredMessage_When_Logging_Then_ItsArgumentsAreNotFormatted)
{
    int formatted = 0;

    as::log::debug(testContext, "{}", CountedFormat{&formatted});
    EXPECT_EQ(formatted, 0);
    EXPECT_EQ(m_sink->size(), 0U);

    testContext.setLevel(Level::Debug);
    as::log::debug(testContext, "{}", CountedFormat{&formatted});
    EXPECT_EQ(formatted, 1);
    EXPECT_EQ(m_sink->size(), 1U);
}

// AS-LG-006
TEST_F(LogTest, Given_NewSink_When_SetSinkReturns_Then_MessagesGoToTheNewSinkOnly)
{
    const auto second = std::make_shared<RecordingSink>();

    as::log::info(testContext, "first");
    as::log::setSink(second);
    as::log::info(testContext, "second");

    ASSERT_EQ(m_sink->size(), 1U);
    EXPECT_EQ(m_sink->records().at(0).message, "first");
    ASSERT_EQ(second->size(), 1U);
    EXPECT_EQ(second->records().at(0).message, "second");
}

// AS-LG-006
TEST_F(LogTest, Given_ThreadsLogging_When_SinkIsReplacedConcurrently_Then_EveryMessageReachesExactlyOneSink)
{
    constexpr int threadCount = 4;
    constexpr int messagesPerThread = 2000;
    const auto other = std::make_shared<RecordingSink>();
    std::atomic<int> finished{0};

    std::vector<std::thread> loggers;
    loggers.reserve(threadCount);
    for (int t = 0; t < threadCount; ++t) {
        loggers.emplace_back([&finished] {
            for (int i = 0; i < messagesPerThread; ++i) {
                as::log::info(testContext, "message {}", i);
            }
            finished.fetch_add(1);
        });
    }
    while (finished.load() < threadCount) {
        as::log::setSink(other);
        as::log::setSink(m_sink);
    }
    for (std::thread& logger : loggers) {
        logger.join();
    }

    EXPECT_EQ(m_sink->size() + other->size(), static_cast<std::size_t>(threadCount) * messagesPerThread);
}

// AS-LG-007
TEST_F(LogTest, Given_LibraryContext_When_Logging_Then_ItsIdIsASFT)
{
    EXPECT_EQ(as::log::libraryContext().id(), "ASFT");

    as::log::info(as::log::libraryContext(), "from the library");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).context, &as::log::libraryContext());
}

// AS-LG-008
TEST_F(LogTest, Given_FatalMessage_When_Logging_Then_TheProcessKeepsRunning)
{
    as::log::fatal(testContext, "fatal does not terminate");
    as::log::fatal("neither does the default form");

    EXPECT_EQ(m_sink->size(), 2U);
}

// AS-LG-012
TEST_F(LogTest, Given_NoContextArgument_When_Logging_Then_TheDefaultContextIsUsed)
{
    as::log::info("no context");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).context, &as::log::defaultContext());
    EXPECT_EQ(as::log::defaultContext().id(), "DFLT");
    EXPECT_EQ(as::log::defaultContext().description(), "default");
}

// AS-LG-012
TEST_F(LogTest, Given_EachLogFunctionWithoutContext_When_Logging_Then_SinkReceivesItsLevelAndMessage)
{
    as::log::defaultContext().setLevel(Level::Verbose);

    as::log::fatal("value {}", 7);
    as::log::error("value {}", 7);
    as::log::warn("value {}", 7);
    as::log::info("value {}", 7);
    as::log::debug("value {}", 7);
    as::log::verbose("value {}", 7);

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), allLevels.size());
    for (std::size_t i = 0; i < allLevels.size(); ++i) {
        EXPECT_EQ(records.at(i).level, allLevels.at(i));
        EXPECT_EQ(records.at(i).message, "value 7");
    }
}

// AS-LG-013
TEST_F(LogTest, Given_NewContext_When_Logging_Then_FilterLevelIsInfo)
{
    const Context fresh{"NEW", "fresh context"};
    EXPECT_EQ(fresh.level(), Level::Info);

    as::log::debug(fresh, "dropped");
    as::log::info(fresh, "delivered");

    const std::vector<Record> records = m_sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records.at(0).message, "delivered");
}

// AS-LG-013
TEST_F(LogTest, Given_Context_When_LevelIsChanged_Then_LevelReturnsTheNewValue)
{
    testContext.setLevel(Level::Verbose);
    EXPECT_EQ(testContext.level(), Level::Verbose);
    testContext.setLevel(Level::Fatal);
    EXPECT_EQ(testContext.level(), Level::Fatal);
}

// AS-LG-013
TEST_F(LogTest, Given_ThreadChangingTheLevel_When_AnotherThreadLogs_Then_NoDataRace)
{
    std::atomic<bool> stop{false};
    std::thread changer([&stop] {
        while (!stop.load()) {
            testContext.setLevel(Level::Debug);
            testContext.setLevel(Level::Warn);
        }
    });

    for (int i = 0; i < 5000; ++i) {
        as::log::info(testContext, "racing {}", i);
    }
    stop.store(true);
    changer.join();

    EXPECT_LE(m_sink->size(), 5000U);
}

// AS-LG-015
TEST_F(LogTest, Given_SinkWithFlush_When_LogFlushIsCalled_Then_TheActiveSinkIsFlushed)
{
    const auto flushing = std::make_shared<FlushCountingSink>();
    as::log::setSink(flushing);

    as::log::flush();

    EXPECT_EQ(flushing->flushCount(), 1);
}

// AS-LG-015
TEST_F(LogTest, Given_SinkWithoutFlush_When_LogFlushIsCalled_Then_NothingHappens)
{
    as::log::flush();

    EXPECT_EQ(m_sink->size(), 0U);
}
