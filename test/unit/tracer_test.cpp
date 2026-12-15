// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/log.h"
#include "as/testing/tracer.h"
#include "recording_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

static_assert(!std::is_copy_constructible_v<as::testing::MoveTracer>);
static_assert(!std::is_copy_assignable_v<as::testing::MoveTracer>);
static_assert(std::is_nothrow_move_constructible_v<as::testing::MoveTracer>);
static_assert(std::is_copy_constructible_v<as::testing::CopyTracer>);
static_assert(std::is_nothrow_move_constructible_v<as::testing::CopyTracer>);

class TracerTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_sink = std::make_shared<as::testing_support::RecordingSink>();
        as::log::setSink(m_sink);
        m_savedLevel = as::testing::logContext().level();
        as::testing::logContext().setLevel(as::log::Level::Debug);
    }

    void TearDown() override
    {
        as::testing::logContext().setLevel(m_savedLevel);
        as::log::setSink(nullptr);
    }

    [[nodiscard]] std::vector<std::string> texts() const
    {
        std::vector<std::string> result;
        for (const auto& message : m_sink->messages()) {
            if (message.contextId == as::testing::logContext().id() && message.level == as::log::Level::Debug) {
                result.push_back(message.text);
            }
        }
        return result;
    }

    [[nodiscard]] bool logged(const std::string& fragment) const
    {
        const auto all = texts();
        return std::ranges::any_of(all, [&](const std::string& text) { return text.find(fragment) != std::string::npos; });
    }

private:
    std::shared_ptr<as::testing_support::RecordingSink> m_sink;
    as::log::Level m_savedLevel = as::log::Level::Info;
};

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-TS-008
TEST_F(TracerTest, Given_NewTracers_When_Inspected_Then_CountsAreZeroAndOneIsAlive)
{
    const as::testing::MoveTracer move;
    const as::testing::CopyTracer copy;

    EXPECT_EQ(move.stats().moves(), 0);
    EXPECT_EQ(move.stats().alive(), 1);
    EXPECT_EQ(copy.stats().copies(), 0);
    EXPECT_EQ(copy.stats().moves(), 0);
    EXPECT_EQ(copy.stats().alive(), 1);
}

// AS-TS-008
TEST_F(TracerTest, Given_MoveTracer_When_MovedAlong_Then_TheOriginalsStatsCountEveryMove)
{
    as::testing::MoveTracer original;
    const auto stats = original.stats();

    as::testing::MoveTracer second{std::move(original)};
    const as::testing::MoveTracer third{std::move(second)};

    EXPECT_EQ(stats.moves(), 2);
    EXPECT_EQ(third.stats().moves(), 2);
}

// AS-TS-008
TEST_F(TracerTest, Given_CopyTracer_When_CopiedAndMoved_Then_CountsAreSeparateAndShared)
{
    as::testing::CopyTracer original;
    const auto stats = original.stats();

    const as::testing::CopyTracer copy{original};
    const as::testing::CopyTracer copyOfCopy{copy}; // NOLINT(performance-unnecessary-copy-initialization): the copy is what is tested.
    const as::testing::CopyTracer moved{std::move(original)};

    EXPECT_EQ(stats.copies(), 2);
    EXPECT_EQ(stats.moves(), 1);
    EXPECT_EQ(copyOfCopy.stats().copies(), 2);
}

// AS-TS-008
TEST_F(TracerTest, Given_Assignments_When_Performed_Then_TheyCountAsCopyAndMove)
{
    as::testing::CopyTracer first;
    as::testing::CopyTracer second;
    const auto firstStats = first.stats();
    const auto secondStats = second.stats();

    second = first;
    EXPECT_EQ(firstStats.copies(), 1);
    EXPECT_EQ(secondStats.alive(), 0) << "the assigned-to object left its old counts";
    EXPECT_EQ(firstStats.alive(), 2);

    second = std::move(first);
    EXPECT_EQ(firstStats.moves(), 1);
}

// AS-TS-008
TEST_F(TracerTest, Given_TwoOriginals_When_Used_Then_TheirCountsAreIndependent)
{
    const as::testing::CopyTracer a;
    const as::testing::CopyTracer b;

    const as::testing::CopyTracer copyOfA{a}; // NOLINT(performance-unnecessary-copy-initialization): the copy is what is tested.

    EXPECT_EQ(copyOfA.stats().copies(), 1);
    EXPECT_EQ(a.stats().copies(), 1);
    EXPECT_EQ(b.stats().copies(), 0);
}

// AS-TS-008
TEST_F(TracerTest, Given_ManyObjects_When_Created_Then_SequenceNumbersAreUnique)
{
    as::testing::CopyTracer original;
    const auto originalSequence = original.sequence();
    const as::testing::CopyTracer copy{original};
    const as::testing::CopyTracer moved{std::move(original)};
    const as::testing::MoveTracer other;

    const std::set<unsigned long long> sequences{originalSequence, copy.sequence(), moved.sequence(), other.sequence()};

    EXPECT_EQ(sequences.size(), 4U);
}

// AS-TS-008
TEST_F(TracerTest, Given_UserValue_When_CopiedAndMoved_Then_ItTravelsWithTheObject)
{
    const as::testing::CopyTracer original{42};
    as::testing::CopyTracer copy{original};
    const as::testing::CopyTracer moved{std::move(copy)};
    const as::testing::MoveTracer plain;

    EXPECT_EQ(original.value(), 42);
    EXPECT_EQ(moved.value(), 42);
    EXPECT_EQ(plain.value(), 0);
}

// AS-TS-008 / the last object's destruction is observable
TEST_F(TracerTest, Given_ObjectsOfOneOriginal_When_AllDestroyed_Then_StatsReportIt)
{
    std::optional<as::testing::CopyTracer> original{std::in_place};
    const auto stats = original->stats();
    std::optional<as::testing::CopyTracer> copy{original};
    EXPECT_FALSE(stats.allDestroyed());
    EXPECT_EQ(stats.alive(), 2);

    original.reset();
    EXPECT_FALSE(stats.allDestroyed());
    EXPECT_EQ(stats.alive(), 1);

    copy.reset();
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-TS-008 / a moved-from object is still alive until destroyed
TEST_F(TracerTest, Given_MovedFromObject_When_StillInScope_Then_ItCountsAsAlive)
{
    std::optional<as::testing::MoveTracer> original{std::in_place};
    const auto stats = original->stats();
    // The moved-from tracer must stay inside original until reset(). Moving the optional makes that reset a use-after-move.
    // NOLINTNEXTLINE(bugprone-optional-value-conversion)
    std::optional<as::testing::MoveTracer> moved{std::move(*original)};

    original.reset();
    EXPECT_FALSE(stats.allDestroyed());

    moved.reset();
    EXPECT_TRUE(stats.allDestroyed());
}

// AS-TS-008 / lifecycle messages
TEST_F(TracerTest, Given_Debug_When_ObjectsLiveAndDie_Then_LifecycleIsLoggedUnderTheTestingContext)
{
    {
        as::testing::CopyTracer original{5};
        const as::testing::CopyTracer copy{original};
        const as::testing::CopyTracer moved{std::move(original)};
    }

    EXPECT_TRUE(logged("constructed"));
    EXPECT_TRUE(logged("copied"));
    EXPECT_TRUE(logged("moved"));
    EXPECT_TRUE(logged("destroyed"));
    EXPECT_EQ(std::ranges::count_if(texts(), [](const std::string& text) { return text.find("destroyed") != std::string::npos; }), 3);
}

// AS-TS-008 / Debug is filtered at the default level
TEST_F(TracerTest, Given_InfoLevel_When_TracerIsCreated_Then_NothingIsLogged)
{
    as::testing::logContext().setLevel(as::log::Level::Info);

    const as::testing::MoveTracer tracer;

    EXPECT_TRUE(texts().empty());
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
