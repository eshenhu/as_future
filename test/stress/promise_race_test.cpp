// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/thread.h"
#include "stress.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using PromiseRaceTest = as::stress::StressTest;

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-FP-025: any thread can fulfill a promise or attach a continuation, concurrently, and the continuation receives the
// value exactly once.
TEST_F(PromiseRaceTest, Given_FulfillAndAttachOnTwoThreads_When_Raced_Then_EveryContinuationRunsOnceWithItsValue)
{
    std::atomic<int> runs{0};
    std::atomic<long> sum{0};
    {
        as::Thread consumer{"consumer"};
        const as::Context context{consumer.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            as::Promise<int> promise;
            as::Future<int> future = promise.future();
            as::stress::runConcurrently([promise = std::move(promise), round] { promise.fulfill(round); },
                                        [&runs, &sum, &context, future = std::move(future)] {
                                            std::ignore = future.then(context, [&runs, &sum](int value) {
                                                ++runs;
                                                sum += value;
                                            });
                                        });
        }
        consumer.syncJoin();
    }

    constexpr long rounds = as::stress::kRounds;
    EXPECT_EQ(runs.load(), as::stress::kRounds);
    EXPECT_EQ(sum.load(), rounds * (rounds - 1) / 2);
}

// AS-FP-025: the value is released once both sides are gone, whichever side drops first.
TEST_F(PromiseRaceTest, Given_FulfillAndDropFutureOnTwoThreads_When_Raced_Then_TheValueIsReleased)
{
    for (int round = 0; round < as::stress::kRounds; ++round) {
        auto token = std::make_shared<int>(round);
        const std::weak_ptr<int> observer = token;
        as::Promise<std::shared_ptr<int>> promise;
        as::Future<std::shared_ptr<int>> future = promise.future();

        as::stress::runConcurrently(
            [promise = std::move(promise), token = std::move(token)]() mutable { promise.fulfill(std::move(token)); },
            [future = std::move(future)]() mutable { const as::Future<std::shared_ptr<int>> dropped = std::move(future); });

        EXPECT_TRUE(observer.expired()) << "round " << round;
    }
}

// AS-FP-025: a continuation is released without running when its promise is dropped, also while it is being attached.
TEST_F(PromiseRaceTest, Given_DropPromiseAndAttachOnTwoThreads_When_Raced_Then_TheContinuationNeverRunsAndIsReleased)
{
    std::atomic<int> runs{0};
    std::vector<std::weak_ptr<int>> observers;
    {
        as::Thread consumer{"consumer"};
        const as::Context context{consumer.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            auto token = std::make_shared<int>(round);
            observers.emplace_back(token);
            as::Promise<int> promise;
            as::Future<int> future = promise.future();

            as::stress::runConcurrently([promise = std::move(promise)]() mutable { const as::Promise<int> dropped = std::move(promise); },
                                        [&runs, &context, future = std::move(future), token = std::move(token)]() mutable {
                                            std::ignore = future.then(context, [&runs, token = std::move(token)](int) { ++runs; });
                                        });
        }
        consumer.syncJoin();
    }

    EXPECT_EQ(runs.load(), 0);
    for (const auto& observer : observers) {
        EXPECT_TRUE(observer.expired());
    }
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
