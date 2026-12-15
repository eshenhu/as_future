// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// whenOk runs on the context only when the config loads. The following then() is on that same context, so it reads
// the session whenOk stored.
// Run: bazel run //examples:when_ok

#include "as/future.h"
#include "as/log/log.h"
#include "as/thread.h"

#include <memory>
#include <utility>

namespace {

struct Config
{
    int port = 0;
};

struct Session
{
    int port = 0;
};

struct Error
{
    int code = 0;
};

[[nodiscard]] as::FutureExpected<Config, Error> loadConfig(as::Thread& thread)
{
    const as::PromisedExpected<Config, Error> promise;
    as::FutureExpected<Config, Error> future = promise.future();
    thread.post([promise] { promise.fulfill(Config{8080}); });
    return future;
}

[[nodiscard]] as::Expected<Session, Error> openSession(Config config)
{
    return Session{config.port};
}

} // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): a sample lets allocation failure escape main.
int main()
{
    // thisThread() returns a reference to thread-local storage, so keep a copy for run().
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const std::shared_ptr<as::Executor> mainExecutor = as::Executor::thisThread();
    const as::Context context{mainExecutor};
    as::Thread thread{"config"};
    Session session;
    std::ignore = loadConfig(thread)
                      .whenOk(context,
                              [&session](Config config) -> as::Expected<Session, Error> {
                                  const as::Expected<Session, Error> opened = openSession(config);
                                  session = opened.value();
                                  return opened;
                              })
                      .then(context, [&session, &thread, mainExecutor](const as::Expected<Session, Error>&) {
                          as::log::info("session on port {}", session.port);
                          thread.syncJoin();
                          mainExecutor->stop(0);
                      });
    return mainExecutor->run();
}
