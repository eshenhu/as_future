// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// whenAll waits for both downloads, then one continuation on the context stores the pair.
// Run: bazel run //examples:when_all

#include "as/composition.h"
#include "as/log/log.h"
#include "as/thread.h"

#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace {

struct Image
{
    int id = 0;
};

struct Text
{
    std::string words;
};

struct Shown
{
    int id = 0;
    std::string words;
};

[[nodiscard]] as::Future<Image> downloadImage(as::Thread& thread, int id)
{
    const as::Promise<Image> promise;
    as::Future<Image> future = promise.future();
    thread.post([promise, id] { promise.fulfill(Image{id}); });
    return future;
}

[[nodiscard]] as::Future<Text> downloadText(as::Thread& thread, int id)
{
    const as::Promise<Text> promise;
    as::Future<Text> future = promise.future();
    thread.post([promise, id] { promise.fulfill(Text{"caption-" + std::to_string(id)}); });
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
    as::Thread thread{"download"};
    Shown shown;
    std::ignore = as::whenAll(context, downloadImage(thread, 42), downloadText(thread, 42))
                      .then(context, [&shown, &thread, mainExecutor](const std::tuple<Image, Text>& results) {
                          const auto& [image, text] = results;
                          shown.id = image.id;
                          shown.words = text.words;
                          as::log::info("showing image {} with {}", shown.id, shown.words);
                          thread.syncJoin();
                          mainExecutor->stop(0);
                      });
    return mainExecutor->run();
}
