// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// An as::Thread calls the bound callback. bind() runs it on the context, so the callback stores `received` there.
// Run: bazel run //examples:bind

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
    as::Thread thread{"external"};
    int received = 0;
    const auto onData = context.bind([&received, &thread, mainExecutor](int data) {
        received = data;
        as::log::info("received {}", received);
        thread.syncJoin();
        mainExecutor->stop(0);
    });
    thread.post([onData] { std::ignore = onData(42); });
    return mainExecutor->run();
}
