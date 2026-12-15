// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/attribute.h"
#include "as/context.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/signal.h"
#include "as/subscription.h"
#include "as/thread.h"
#include "stress.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <latch>
#include <memory>
#include <mutex>
#include <numeric>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using SignalRaceTest = as::stress::StressTest;

/** @brief Notifications each notifying thread sends in one round. */
constexpr int kNotifications = 20;

/** @brief Futures from next() that one round fulfils. */
constexpr int kNextFutures = 3;

/** @brief Changes the setter thread makes in one round. */
constexpr int kChanges = 20;

/** @brief Wait until everything posted to @p executor before this call has run. */
void drain(const as::Thread& thread)
{
    std::latch reached{1};
    thread.executor()->post([&reached] { reached.count_down(); });
    reached.wait();
}

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-SB-002, AS-SB-003: notifying threads race reset() and the destructor of the subscription. A notification that starts
// after the call returned never reaches the subscriber, and its captures are released once the running notifications are done.
TEST_F(SignalRaceTest, Given_NotifiersRacingReset_When_SubscriptionEnds_Then_NothingStartsAfterwardsAndCapturesAreReleased)
{
    long totalCalls = 0;
    for (int round = 0; round < as::stress::kRounds; ++round) {
        const as::Signal<int> signal;
        auto capture = std::make_shared<int>(0);
        const std::weak_ptr<int> observer = capture;
        std::atomic<int> calls{0};
        as::Subscription subscription = signal.subscribe([&calls, capture = std::move(capture)](int) { ++calls; });
        const bool useDestructor = round % 2 == 0;

        as::stress::runConcurrently(
            [&signal] {
                for (int i = 0; i < kNotifications; ++i) {
                    signal.notify(i);
                }
            },
            [&signal] {
                for (int i = 0; i < kNotifications; ++i) {
                    signal.notify(i);
                }
            },
            [&subscription, useDestructor] {
                if (useDestructor) {
                    const as::Subscription ended = std::move(subscription); // the destructor ends it
                } else {
                    subscription.reset();
                }
            });

        const int callsAtEnd = calls.load();
        signal.notify(1);
        EXPECT_EQ(calls.load(), callsAtEnd) << "round " << round;
        EXPECT_TRUE(observer.expired()) << "round " << round;
        totalCalls += callsAtEnd;
    }
    EXPECT_GE(totalCalls, 0);
}

// AS-SG-005, AS-SG-012: a subscriber destroys the signal that is notifying it, while other threads end their subscriptions.
// The futures of next() that the notification started are still fulfilled.
TEST_F(SignalRaceTest, Given_SubscriberDestroyingItsSignal_When_OtherThreadsEndSubscriptions_Then_NextFuturesAreStillFulfilled)
{
    std::atomic<int> fulfilled{0};
    {
        as::Thread owner{"owner"};
        const as::Context context{owner.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            auto signal = std::make_unique<as::Signal<int>>();
            as::Subscription destroyer = signal->subscribe([&signal](int) { signal.reset(); });
            as::Subscription first = signal->subscribe([](int) {});
            as::Subscription second = signal->subscribe([](int) {});
            for (int i = 0; i < kNextFutures; ++i) {
                std::ignore = signal->next().then(context, [&fulfilled](int) { ++fulfilled; });
            }

            as::stress::runConcurrently([&signal] { signal->notify(1); }, [&first] { first.reset(); }, [&second] { second.reset(); });

            EXPECT_EQ(signal, nullptr) << "round " << round;
            destroyer.reset();
        }
        drain(owner);
        owner.syncJoin();
    }

    EXPECT_EQ(fulfilled.load(), as::stress::kRounds * kNextFutures);
}

// AS-SG-008, AS-SG-010: the context stops on its executor thread while another thread notifies a signal that posts to it.
// Nothing runs after the stop, and the captures are released at it.
TEST_F(SignalRaceTest, Given_NotifierRacingContextReset_When_ContextStops_Then_NothingRunsAfterTheStopAndCapturesAreReleased)
{
    long totalRuns = 0;
    {
        as::Thread owner{"owner"};
        as::Context context{owner.executor()};

        for (int round = 0; round < as::stress::kRounds; ++round) {
            const as::Signal<int> signal;
            std::atomic<bool> resetDone{false};
            std::atomic<int> runs{0};
            std::atomic<int> runsAfterReset{0};
            auto capture = std::make_shared<int>(0);
            const std::weak_ptr<int> observer = capture;
            signal.subscribe(context, [&, capture = std::move(capture)](int) {
                ++runs;
                if (resetDone.load()) {
                    ++runsAfterReset;
                }
            });

            as::stress::runConcurrently(
                [&signal, &resetDone] {
                    for (int i = 0; i < kNotifications && !resetDone.load(); ++i) {
                        signal.notify(i);
                        std::this_thread::yield();
                    }
                    while (!resetDone.load()) {
                        std::this_thread::yield();
                    }
                    signal.notify(-1);
                },
                [&owner, &context, &resetDone] {
                    owner.executor()->post([&context, &resetDone] {
                        context.reset();
                        resetDone.store(true);
                    });
                });
            drain(owner);

            EXPECT_EQ(runsAfterReset.load(), 0) << "round " << round;
            EXPECT_TRUE(observer.expired()) << "round " << round;
            totalRuns += runs.load();
        }
        drain(owner);
        owner.syncJoin();
    }
    EXPECT_GE(totalRuns, 0);
}

// AS-AB-007, AS-AB-008: set() races a synchronous subscribe. The subscriber sees the value at subscription time and every
// later change exactly once. The order may differ only around the replay.
TEST_F(SignalRaceTest, Given_SetRacingSynchronousSubscribe_When_Joined_Then_EveryChangeArrivesExactlyOnce)
{
    for (int round = 0; round < as::stress::kRounds; ++round) {
        as::Attribute<int> attribute{0};
        std::mutex mutex;
        std::vector<int> received;
        int replayed = -1;
        as::Subscription subscription;

        as::stress::runConcurrently(
            [&attribute] {
                for (int value = 1; value <= kChanges; ++value) {
                    attribute.set(value);
                }
            },
            [&] {
                const std::thread::id subscriberThread = std::this_thread::get_id();
                // subscriberThread is copied: the lambda outlives this stack frame, because set() may still call it.
                subscription = attribute.subscribe([&, subscriberThread](int value) {
                    const std::scoped_lock lock(mutex);
                    received.push_back(value);
                    if (std::this_thread::get_id() == subscriberThread && replayed < 0) {
                        replayed = value;
                    }
                });
            });

        ASSERT_GE(replayed, 0) << "round " << round;
        std::vector<int> expected(static_cast<std::size_t>(kChanges - replayed + 1));
        std::iota(expected.begin(), expected.end(), replayed);
        std::ranges::sort(received);
        EXPECT_EQ(received, expected) << "round " << round;
    }
}

// AS-AB-007, AS-AB-008: set() races a contextual subscribe. The replay comes first, then every change in order, none lost
// and none twice.
TEST_F(SignalRaceTest, Given_SetRacingContextualSubscribe_When_Drained_Then_ValuesArriveInOrderWithoutGaps)
{
    as::Thread owner{"owner"};
    const as::Context context{owner.executor()};

    for (int round = 0; round < as::stress::kRounds; ++round) {
        as::Attribute<int> attribute{0};
        std::vector<int> received; // only touched on the executor thread, read after drain()

        as::stress::runConcurrently(
            [&attribute] {
                for (int value = 1; value <= kChanges; ++value) {
                    attribute.set(value);
                }
            },
            [&] { attribute.subscribe(context, [&received](int value) { received.push_back(value); }); });
        drain(owner);

        ASSERT_FALSE(received.empty()) << "round " << round;
        std::vector<int> expected(static_cast<std::size_t>(kChanges - received.front() + 1));
        std::iota(expected.begin(), expected.end(), received.front());
        EXPECT_EQ(received, expected) << "round " << round;
    }
    owner.syncJoin();
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
