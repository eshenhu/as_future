// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// map() takes no context: it only returns a value, on the thread that fulfills the promise.
// then() runs on the context, so it stores that value.
// Run: bazel run //examples:map_and_then

#include "as/future.h"
#include "as/log/log.h"
#include "as/thread.h"

#include <memory>
#include <utility>

// NOLINTNEXTLINE(bugprone-exception-escape): a sample lets allocation failure escape main.
int main()
{
    // thisThread() returns a reference to thread-local storage, so keep a copy for run().
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const std::shared_ptr<as::Executor> mainExecutor = as::Executor::thisThread();
    const as::Context context{mainExecutor};
    as::Thread fulfiller{"fulfill"};
    const as::Promise<int> promise;
    const as::Future<int> future = promise.future();
    int doubled = 0;
    // Attached before fulfill, so map() runs on the fulfilling thread rather than inline in main.
    std::ignore = future.map([](int value) noexcept { return value * 2; }).then(context, [&doubled, &fulfiller, mainExecutor](int value) {
        doubled = value;
        as::log::info("doubled value is {}", doubled);
        fulfiller.syncJoin();
        mainExecutor->stop(0);
    });
    fulfiller.post([promise] { promise.fulfill(21); });
    return mainExecutor->run();
}
