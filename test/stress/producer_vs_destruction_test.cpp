// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/composition.h"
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
#include <tuple>
#include <utility>
#include <vector>

namespace {

using ProducerVsDestructionTest = as::stress::StressTest;

/** @brief Results the worker is asked for in each round. */
constexpr int kRequestsPerRound = 8;

/** @brief Busy tasks posted to the worker in each round, so that results are still pending when the consumer goes away. */
constexpr int kBusyTasksPerRound = 2;

/** @brief Iterations of one busy task. */
constexpr int kBusyIterations = 200;

/** @brief What the continuations and captures record. It outlives both threads, which are joined before the checks. */
struct Record
{
    std::shared_ptr<as::Executor> consumerExecutor;
    std::atomic<int> runs{0};
    std::atomic<int> runsAfterDestruction{0};
    std::atomic<int> runsOffConsumerThread{0};
    std::atomic<int> releases{0};
    std::atomic<int> destructionsOffConsumerThread{0};
    std::atomic<long> busyWork{0};
    std::atomic<int> workAfterwards{0};
};

/** @brief A continuation capture. A moved-from probe records nothing, so every capture is counted once. */
class Probe
{
public:
    Probe(Record& record, std::shared_ptr<std::atomic<bool>> consumerDestroyed)
        : m_record{&record}
        , m_consumerDestroyed{std::move(consumerDestroyed)}
    {}

    Probe(Probe&& other) noexcept
        : m_record{std::exchange(other.m_record, nullptr)}
        , m_consumerDestroyed{std::move(other.m_consumerDestroyed)}
        , m_tracer{std::move(other.m_tracer)}
    {}

    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;
    Probe& operator=(Probe&&) = delete;

    ~Probe()
    {
        if (m_record != nullptr) {
            ++m_record->releases;
        }
    }

    [[nodiscard]] as::testing::TracerStats stats() const noexcept
    {
        return m_tracer.stats();
    }

    void markRun() const noexcept
    {
        ++m_record->runs;
        if (!m_record->consumerExecutor->isThisThread()) {
            ++m_record->runsOffConsumerThread;
        }
        if (m_consumerDestroyed->load()) {
            ++m_record->runsAfterDestruction;
        }
    }

private:
    Record* m_record;
    std::shared_ptr<std::atomic<bool>> m_consumerDestroyed;
    as::testing::MoveTracer m_tracer;
};

/** @brief An object that owns a context, as an application class would. It is destroyed on its executor thread. */
class Consumer
{
public:
    Consumer(Record& record, std::shared_ptr<as::Executor> executor)
        : m_record{record}
        , m_context{std::move(executor)}
    {}

    Consumer(const Consumer&) = delete;
    Consumer& operator=(const Consumer&) = delete;
    Consumer(Consumer&&) = delete;
    Consumer& operator=(Consumer&&) = delete;

    ~Consumer()
    {
        if (!m_record.consumerExecutor->isThisThread()) {
            ++m_record.destructionsOffConsumerThread;
        }
    }

    [[nodiscard]] const as::Context& context() const noexcept
    {
        return m_context;
    }

private:
    Record& m_record;
    as::Context m_context; // declared last, so it is destroyed first
};

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-CM-015, AS-CX-022, AS-BK-003: results of execute(thread, ...) are in flight while the consumer that owns the
// continuations is destroyed on its executor thread. No continuation runs after the destruction, every capture is
// released once, and the worker keeps serving other work.
TEST_F(ProducerVsDestructionTest,
       Given_ExecuteOnWorkerInFlight_When_ConsumerDestroyedOnItsThread_Then_NoContinuationRunsAfterwardsAndCapturesReleasedOnce)
{
    Record record;
    std::vector<as::testing::TracerStats> stats;
    {
        as::Thread worker{"worker"};
        as::Thread consumerThread{"consumer"};
        record.consumerExecutor = consumerThread.executor();

        for (int round = 0; round < as::stress::kRounds; ++round) {
            // One flag per round: the destruction task of a round may still be queued when the next round starts.
            const auto consumerDestroyed = std::make_shared<std::atomic<bool>>(false);
            auto consumer = std::make_unique<Consumer>(record, consumerThread.executor());
            for (int request = 0; request < kRequestsPerRound; ++request) {
                std::optional<Probe> probe{std::in_place, record, consumerDestroyed};
                stats.push_back(probe->stats());
                std::ignore = as::execute(
                                  worker, [](int value) { return value + 1; }, request)
                                  .then(consumer->context(), [probe = std::move(*probe)](int) { probe.markRun(); });
                probe.reset();
            }

            as::stress::runConcurrently(
                [&consumerThread, consumerDestroyed, consumer = std::move(consumer)]() mutable {
                    consumerThread.executor()->post([consumerDestroyed, consumer = std::move(consumer)]() mutable {
                        consumer.reset();
                        consumerDestroyed->store(true);
                    });
                },
                [&worker, &record] {
                    for (int task = 0; task < kBusyTasksPerRound; ++task) {
                        worker.executor()->post([&record] {
                            for (int i = 0; i < kBusyIterations; ++i) {
                                ++record.busyWork;
                            }
                        });
                    }
                });

            // The worker is still alive and serves unrelated work after the consumer is gone.
            worker.executor()->post([&record] { ++record.workAfterwards; });
        }
        consumerThread.syncJoin();
        worker.syncJoin();
    }

    EXPECT_EQ(record.runsAfterDestruction.load(), 0);
    EXPECT_EQ(record.runsOffConsumerThread.load(), 0);
    EXPECT_EQ(record.destructionsOffConsumerThread.load(), 0);
    EXPECT_EQ(record.releases.load(), as::stress::kRounds * kRequestsPerRound);
    EXPECT_EQ(record.busyWork.load(), static_cast<long>(as::stress::kRounds) * kBusyTasksPerRound * kBusyIterations);
    EXPECT_EQ(record.workAfterwards.load(), as::stress::kRounds);
    for (const auto& roundStats : stats) {
        EXPECT_TRUE(roundStats.allDestroyed());
    }
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
