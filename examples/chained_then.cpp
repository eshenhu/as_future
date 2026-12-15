// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// The download and both continuations use one context. The download is posted to it, and the continuations run there,
// so they share `saved` with no lock.
// Run: bazel run //examples:chained_then

#include "as/context.h"
#include "as/future.h"
#include "as/log/log.h"

#include <memory>
#include <string>
#include <utility>

namespace {

struct Image
{
    int id = 0;
};

[[nodiscard]] as::Future<Image> downloadImage(const as::Context& context, int id)
{
    const as::Promise<Image> promise;
    as::Future<Image> future = promise.future();
    context.post([promise, id] { promise.fulfill(Image{id}); });
    return future;
}

[[nodiscard]] std::string encodeImageBase64(const Image& image)
{
    return std::to_string(image.id);
}

} // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): a sample lets allocation failure escape main.
int main()
{
    // thisThread() returns a reference to thread-local storage, so keep a copy for run().
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const std::shared_ptr<as::Executor> mainExecutor = as::Executor::thisThread();
    const as::Context context{mainExecutor};
    std::string saved;
    std::ignore = downloadImage(context, 42)
                      .then(context,
                            [&saved](const Image& image) {
                                saved = encodeImageBase64(image);
                                return saved;
                            })
                      .then(context, [&saved, mainExecutor](const std::string&) {
                          as::log::info("saved encoded image {}", saved);
                          mainExecutor->stop(0);
                      });
    return mainExecutor->run();
}
