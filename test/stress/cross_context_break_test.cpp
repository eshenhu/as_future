// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/testing/tracer.h"
#include "as/thread.h"
#include "stress.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using CrossContextBreakTest = as::stress::StressTest;

/** @brief Busy tasks posted to the downstream thread in each round, so that it is occupied while the chain breaks. */
constexpr int kBusyTasksPerRound = 3;

/** @brief Iterations of one busy task. */
constexpr int kBusyIterations = 200;

/** @brief What the downstream captures record. It outlives both threads, which are joined before the checks. */
struct BreakRecord
{
    std::shared_ptr<as::Executor> downstream;
    std::atomic<int> releases{0};
    std::atomic<int> releasesOffDownstreamThread{0};
    std::atomic<int> runs{0};
    std::atomic<long> busyWork{0};
};

/** @brief A downstream capture: records where it is destroyed. A moved-from probe records nothing. */
class ReleaseProbe
{
public:
    explicit ReleaseProbe(BreakRecord& record)
        : m_record{&record}
    {}

    ReleaseProbe(ReleaseProbe&& other) noexcept
        : m_record{std::exchange(other.m_record, nullptr)}
        , m_tracer{std::move(other.m_tracer)}
    {}

    ReleaseProbe(const ReleaseProbe&) = delete;
    ReleaseProbe& operator=(const ReleaseProbe&) = delete;
    ReleaseProbe& operator=(ReleaseProbe&&) = delete;

    ~ReleaseProbe()
    {
        if (m_record == nullptr) {
            return;
        }
        ++m_record->releases;
        if (!m_record->downstream->isThisThread()) {
            ++m_record->releasesOffDownstreamThread;
        }
    }

    [[nodiscard]] as::testing::TracerStats stats() const noexcept
    {
        return m_tracer.stats();
    }

    void markRun() const noexcept
    {
        ++m_record->runs;
    }

private:
    BreakRecord* m_record;
    as::testing::MoveTracer m_tracer;
};

/** @brief Occupy the downstream thread for a moment. */
void postBusyTasks(as::Executor& executor, BreakRecord& record)
{
    for (int task = 0; task < kBusyTasksPerRound; ++task) {
        executor.post([&record] {
            for (int i = 0; i < kBusyIterations; ++i) {
                ++record.busyWork;
            }
        });
    }
}

/** @brief Check what every test of this file expects once both threads are joined. */
void expectEveryCaptureReleasedOnceOnDownstream(const BreakRecord& record, const std::vector<as::testing::TracerStats>& stats)
{
    EXPECT_EQ(record.runs.load(), 0);
    EXPECT_EQ(record.releases.load(), as::stress::kRounds);
    EXPECT_EQ(record.releasesOffDownstreamThread.load(), 0);
    for (const auto& roundStats : stats) {
        EXPECT_TRUE(roundStats.allDestroyed());
    }
}

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-BK-003, AS-BK-015, AS-CX-022: the upstream context is reset on its own thread while the downstream thread is busy.
// The downstream capture is destroyed once, on the downstream thread, and its continuation never runs. The contexts are
// destroyed after both threads were joined.
TEST_F(CrossContextBreakTest, Given_ChainAcrossTwoThreads_When_UpstreamContextIsReset_Then_DownstreamCaptureIsReleasedOnceOnItsOwnThread)
{
    BreakRecord record;
    std::vector<as::testing::TracerStats> stats;
    {
        as::Thread upstream{"upstream"};
        as::Thread downstream{"downstream"};
        record.downstream = downstream.executor();
        // One upstream context per round: reset() is not thread-safe (AS-CX-010), so the next round must not touch a
        // context whose reset may still be pending. They are destroyed after both threads were joined (AS-CX-022).
        std::vector<std::unique_ptr<as::Context>> upstreamContexts;
        const as::Context downstreamContext{downstream.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            upstreamContexts.push_back(std::make_unique<as::Context>(upstream.executor()));
            as::Context& upstreamContext = *upstreamContexts.back();
            std::optional<ReleaseProbe> probe{std::in_place, record};
            stats.push_back(probe->stats());
            as::Promise<int> promise;
            std::ignore = promise.future()
                              .then(upstreamContext, [](int value) { return value; })
                              .then(downstreamContext, [probe = std::move(*probe)](int) { probe.markRun(); });
            probe.reset();

            as::stress::runConcurrently(
                [&upstream, &upstreamContext, promise = std::move(promise)]() mutable {
                    // The promise dies on the upstream thread, after the reset: dropping it first from another thread would
                    // release the upstream callable off its executor thread, which is the documented abort (AS-CX-022).
                    upstream.executor()->post([&upstreamContext, promise = std::move(promise)] { upstreamContext.reset(); });
                },
                [&downstream, &record] { postBusyTasks(*downstream.executor(), record); });
        }
        upstream.syncJoin();
        downstream.syncJoin();
        upstreamContexts.clear();
    }

    expectEveryCaptureReleasedOnceOnDownstream(record, stats);
}

// AS-BK-001, AS-BK-002, AS-BK-015, AS-CX-022: the last promise of the chain is dropped on a foreign thread while the
// downstream thread is busy. The downstream capture is destroyed once, on the downstream thread, and never runs.
TEST_F(CrossContextBreakTest,
       Given_ChainAcrossTwoThreads_When_PromiseDroppedOnForeignThread_Then_DownstreamCaptureIsReleasedOnceOnItsOwnThread)
{
    BreakRecord record;
    std::vector<as::testing::TracerStats> stats;
    {
        as::Thread upstream{"upstream"};
        as::Thread downstream{"downstream"};
        record.downstream = downstream.executor();
        const as::Context upstreamContext{upstream.executor()};
        const as::Context downstreamContext{downstream.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            std::optional<ReleaseProbe> probe{std::in_place, record};
            stats.push_back(probe->stats());
            as::Promise<int> promise;
            std::ignore = promise.future()
                              .then(upstreamContext, [](int value) { return value; })
                              .then(downstreamContext, [probe = std::move(*probe)](int) { probe.markRun(); });
            probe.reset();

            as::stress::runConcurrently([promise = std::move(promise)]() mutable { const as::Promise<int> dropped = std::move(promise); },
                                        [&downstream, &record] { postBusyTasks(*downstream.executor(), record); });
        }
        upstream.syncJoin();
        downstream.syncJoin();
    }

    expectEveryCaptureReleasedOnceOnDownstream(record, stats);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
