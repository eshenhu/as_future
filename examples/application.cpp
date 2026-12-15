// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// A small program on as::Application: one option, a start step, a stop step, and run().
// It is built so the example keeps compiling; the behaviour of run() is tested elsewhere.
// Run it, and press Ctrl-C to stop it.

#include "as/app/application.h"

#include "as/future.h"
#include "as/log/log.h"

int main(int argc, const char** argv)
{
    as::Application app{argc, argv};
    app.setDescription("Waits until it is asked to stop");
    app.setVersion("0.0.0");
    app.options().add<int>("port,p", "a port number the program reads and logs");
    app.onStart([](const as::Options& options) {
        const int port = options.value<int>("port", 8080);
        as::log::info("started on port {}: press Ctrl-C to stop", port);
        return as::Future<void>{};
    });
    app.onStop([] {
        as::log::info("stopped");
        return as::Future<void>{};
    });
    return app.run();
}
