// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// Cost of the async building blocks: fulfilling a promise into a continuation, a chain of continuations, an inline map, a
// bind wrapper (inline and posted), whenAll / whenAny over a small number of inputs, and signal notifications.
//
//   bazel run --config=opt //benchmark:async_paths -- --benchmark-samples 10
//
// Select a group by tag: "[then]", "[map]", "[bind]", "[composition]", "[signal]".

#include "as/composition.h"
#include "as/context.h"
#include "as/event_loop.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/signal.h"
#include "as/subscription.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {

constexpr std::size_t kChainLength = 4;
constexpr std::size_t kManySubscribers = 16;

/** @brief Run the event loop until nothing is due any more. */
void drain(as::EventLoop& loop)
{
    while (loop.poll()) {
    }
}

// The test cases only group the benchmarks, and select them by tag.
// NOLINTBEGIN(readability-function-cognitive-complexity, misc-use-anonymous-namespace)

TEST_CASE("Fulfilling a promise into a continuation", "[then]")
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context context{loop};
    long sum = 0;

    BENCHMARK("then of one value")
    {
        const as::Promise<int> promise;
        std::ignore = promise.future().then(context, [&sum](int value) { sum += value; });
        promise.fulfill(1);
        drain(*loop);
        return sum;
    };

    BENCHMARK("chain of four thens")
    {
        const as::Promise<int> promise;
        as::Future<int> future = promise.future().then(context, [](int value) { return value + 1; });
        for (std::size_t link = 1; link < kChainLength; ++link) {
            future = future.then(context, [](int value) { return value + 1; });
        }
        std::ignore = future.then(context, [&sum](int value) { sum += value; });
        promise.fulfill(1);
        drain(*loop);
        return sum;
    };
}

TEST_CASE("An inline map", "[map]")
{
    long sum = 0;

    BENCHMARK("map of one value")
    {
        const as::Promise<int> promise;
        std::ignore = promise.future().map([](int value) noexcept { return value + 1; }).map([&sum](int value) noexcept {
            sum += value;
            return value;
        });
        promise.fulfill(1);
        return sum;
    };
}

TEST_CASE("A bind wrapper", "[bind]")
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context context{loop};
    long sum = 0;
    const auto wrapper = context.bind([&sum](int value) { sum += value; });

    BENCHMARK("called on the context thread (inline)")
    {
        std::ignore = wrapper(1);
        return sum;
    };

    BENCHMARK("called from another thread (posted)")
    {
        std::thread caller{[&wrapper] { std::ignore = wrapper(1); }};
        caller.join();
        drain(*loop);
        return sum;
    };
}

TEST_CASE("Composition over a few inputs", "[composition]")
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context context{loop};
    long sum = 0;

    BENCHMARK("whenAll of four futures")
    {
        const as::Promise<int> first;
        const as::Promise<int> second;
        const as::Promise<int> third;
        const as::Promise<int> fourth;
        std::ignore = as::whenAll(context, first.future(), second.future(), third.future(), fourth.future())
                          .then(context, [&sum](std::tuple<int, int, int, int> values) {
                              sum += std::get<0>(values) + std::get<1>(values) + std::get<2>(values) + std::get<3>(values);
                          });
        first.fulfill(1);
        second.fulfill(1);
        third.fulfill(1);
        fourth.fulfill(1);
        drain(*loop);
        return sum;
    };

    BENCHMARK("whenAny of four futures")
    {
        const as::Promise<int> first;
        const as::Promise<int> second;
        const as::Promise<int> third;
        const as::Promise<int> fourth;
        std::ignore = as::whenAny(context, first.future(), second.future(), third.future(), fourth.future())
                          .then(context, [&sum](std::variant<int, int, int, int> value) { sum += std::get<0>(value); });
        first.fulfill(1);
        drain(*loop);
        return sum;
    };
}

TEST_CASE("Signal notifications", "[signal]")
{
    const auto loop = std::make_shared<as::EventLoop>();
    const as::Context context{loop};
    long sum = 0;

    // The baseline: one promise fulfilled into one continuation, the one-shot counterpart of a notification.
    BENCHMARK("then continuation (baseline)")
    {
        const as::Promise<int> promise;
        std::ignore = promise.future().then(context, [&sum](int value) { sum += value; });
        promise.fulfill(1);
        drain(*loop);
        return sum;
    };

    {
        const as::Signal<int> signal;
        const as::Subscription subscription = signal.subscribe([&sum](int value) { sum += value; });
        BENCHMARK("notify, one synchronous subscriber")
        {
            signal.notify(1);
            return sum;
        };
    }

    {
        const as::Signal<int> signal;
        std::vector<as::Subscription> subscriptions;
        subscriptions.reserve(kManySubscribers);
        for (std::size_t i = 0; i < kManySubscribers; ++i) {
            subscriptions.push_back(signal.subscribe([&sum](int value) { sum += value; }));
        }
        BENCHMARK("notify, 16 synchronous subscribers")
        {
            signal.notify(1);
            return sum;
        };
    }

    {
        const as::Signal<int> signal;
        signal.subscribe(context, [&sum](int value) { sum += value; });
        BENCHMARK("notify, one contextual subscriber (post and run)")
        {
            signal.notify(1);
            drain(*loop);
            return sum;
        };
    }

    {
        const as::Signal<int> signal;
        BENCHMARK("next() future, notify and run")
        {
            std::ignore = signal.next().then(context, [&sum](int value) { sum += value; });
            signal.notify(1);
            drain(*loop);
            return sum;
        };
    }
}

// NOLINTEND(readability-function-cognitive-complexity, misc-use-anonymous-namespace)

} // namespace
