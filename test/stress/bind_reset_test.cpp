// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/testing/tracer.h"
#include "as/thread.h"
#include "stress.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <optional>
#include <thread>
#include <tuple>
#include <utility>

namespace {

using BindResetTest = as::stress::StressTest;

/** @brief Calls a wrapper makes after the reset was seen to complete, to prove that late calls do nothing. */
constexpr int kCallsAfterReset = 3;

/** @brief What the callables of one round record. Outlives the round's threads, and the callables are released by the reset. */
struct RoundRecord
{
    std::shared_ptr<as::Executor> executor;
    std::atomic<bool> resetDone{false};
    std::atomic<int> runs{0};
    std::atomic<int> runsOffExecutorThread{0};
    std::atomic<int> runsAfterReset{0};

    void record() noexcept
    {
        ++runs;
        if (!executor->isThisThread()) {
            ++runsOffExecutorThread;
        }
        if (resetDone.load()) {
            ++runsAfterReset;
        }
    }
};

/** @brief Calls a wrapper makes while the reset may still be pending. Bounded, so that the executor's queue cannot flood. */
constexpr int kCallsBeforeReset = 20;

/** @brief Call @p wrapper from this thread while the reset may be pending, then wait for it, then call a few times more. */
template<typename Wrapper>
void callAroundReset(const Wrapper& wrapper, const RoundRecord& record)
{
    for (int call = 0; call < kCallsBeforeReset && !record.resetDone.load(); ++call) {
        wrapper(1);
        std::this_thread::yield();
    }
    while (!record.resetDone.load()) {
        std::this_thread::yield();
    }
    for (int call = 0; call < kCallsAfterReset; ++call) {
        wrapper(1);
    }
}

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CX-010, AS-CX-016, AS-CX-019: foreign threads call copies of bind and bindDeferred wrappers while the owner resets the
// context on the executor thread. Calls before the stop run on the executor thread, calls after it do nothing, and the
// captures are released exactly once. No other Context member runs during reset().
TEST_F(BindResetTest,
       Given_ForeignThreadsCallingWrappers_When_ContextResetOnExecutorThread_Then_CallsRunOnExecutorUntilStopAndCapturesReleasedOnce)
{
    long totalRuns = 0;
    {
        as::Thread owner{"owner"};
        as::Context context{owner.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            RoundRecord record;
            record.executor = owner.executor();
            // A moved-from tracer stays alive until it is destroyed, so keep the originals in optionals and drop them.
            std::optional<as::testing::MoveTracer> bindTracer{std::in_place};
            std::optional<as::testing::MoveTracer> deferredTracer{std::in_place};
            const as::testing::TracerStats bindStats = bindTracer->stats();
            const as::testing::TracerStats deferredStats = deferredTracer->stats();
            const auto bound = context.bind([&record, tracer = std::move(*bindTracer)](int) { record.record(); });
            const auto deferred = context.bindDeferred([&record, tracer = std::move(*deferredTracer)](int) { record.record(); });
            bindTracer.reset();
            deferredTracer.reset();

            as::stress::runConcurrently([bound, &record] { callAroundReset([&bound](int value) { std::ignore = bound(value); }, record); },
                                        [bound, &record] { callAroundReset([&bound](int value) { std::ignore = bound(value); }, record); },
                                        [deferred, &record] { callAroundReset(deferred, record); },
                                        [deferred, &record] { callAroundReset(deferred, record); },
                                        [&owner, &context, &record] {
                                            owner.executor()->post([&context, &record] {
                                                context.reset();
                                                record.resetDone.store(true);
                                            });
                                        });

            EXPECT_EQ(record.runsOffExecutorThread.load(), 0) << "round " << round;
            EXPECT_EQ(record.runsAfterReset.load(), 0) << "round " << round;
            EXPECT_TRUE(bindStats.allDestroyed()) << "round " << round;
            EXPECT_TRUE(deferredStats.allDestroyed()) << "round " << round;
            totalRuns += record.runs.load();
        }
        owner.syncJoin();
    }

    EXPECT_GT(totalRuns, 0);
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
