// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// The promise is fulfilled on an as::Thread. The continuation runs on the context, so it stores the result there.
// Run: bazel run //examples:promise_from_thread

#include "as/future.h"
#include "as/log/log.h"
#include "as/thread.h"

#include <memory>
#include <utility>

namespace {

[[nodiscard]] int syncFibonacci(int index)
{
    if (index < 2) {
        return index;
    }
    int previous = 0;
    int current = 1;
    for (int step = 2; step <= index; ++step) {
        const int next = previous + current;
        previous = current;
        current = next;
    }
    return current;
}

[[nodiscard]] as::Future<int> fibonacci(as::Thread& thread, int index)
{
    const as::Promise<int> promise;
    as::Future<int> future = promise.future();
    thread.post([promise, index] { promise.fulfill(syncFibonacci(index)); });
    return future;
}

} // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): a sample lets allocation failure escape main.
int main()
{
    // thisThread() returns a reference to thread-local storage, so keep a copy for run().
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const std::shared_ptr<as::Executor> mainExecutor = as::Executor::thisThread();
    const as::Context context{mainExecutor};
    as::Thread thread{"compute"};
    int computed = 0;
    std::ignore = fibonacci(thread, 10).then(context, [&computed, &thread, mainExecutor](int value) {
        computed = value;
        as::log::info("fibonacci is {}", computed);
        thread.syncJoin();
        mainExecutor->stop(0);
    });
    return mainExecutor->run();
}
