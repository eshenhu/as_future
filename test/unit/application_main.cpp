// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// The smallest program on Application, the shape of the usage example in application.h. It is built, so the example keeps
// compiling; the behavior of run() is tested in application_run_test.cpp. Run it, and press Ctrl-C to stop it.

#include "as/app/application.h"
#include "as/future.h"
#include "as/log/log.h"

int main(int argc, const char** argv)
{
    as::Application app{argc, argv};
    app.setDescription("Waits for SIGINT or SIGTERM");
    app.setVersion("0.0.0");
    app.onStart([](const as::Options&) {
        as::log::info("started: press Ctrl-C to stop");
        return as::Future<void>{};
    });
    app.onStop([] {
        as::log::info("stopped");
        return as::Future<void>{};
    });
    return app.run();
}
