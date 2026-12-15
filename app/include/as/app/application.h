// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/app/exit_code.h"
#include "as/app/options.h"
#include "as/context.h"
#include "as/function.h"
#include "as/future.h"

#include <atomic>
#include <chrono>
#include <concepts>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace as {

namespace detail {
class ApplicationCore;
struct ApplicationAccess;
} // namespace detail

/**
 * @brief The optional main() facade.
 *
 * Application is the optional main() facade a program's `main()` uses. It reads the command line, starts the runtime,
 * runs the start and stop steps on the main thread, and turns a termination request (a POSIX signal) into an orderly
 * stop. The core library does not depend on it. The steps are `onStart` and `onStop`; there is no subclassing. `run()`
 * blocks until the application stops and returns the exit code.
 *
 * Configure with setDescription(), setVersion(), setStopTimeout(), options(), onStart() and onStop() before `run()`.
 * Configuring afterwards is a contract violation.
 *
 * @par Thread-safety
 * stop() may be called from any thread, once `run()` has started.
 *
 * @code{.cpp}
 * int main(int argc, const char** argv)
 * {
 *     as::Application app{argc, argv};
 *     app.setDescription("Echo server");
 *     app.options().add<int>("port,p", "the port to listen on");
 *     app.onStart([&app](const as::Options& options) {
 *         return startServer(app.context(), options.value<int>("port", 8080));
 *     });
 *     app.onStop([] { return stopServer(); });
 *     app.setStopTimeout(std::chrono::seconds{5});
 *     return app.run();
 * }
 * @endcode
 */
class Application
{
public:
    /**
     * @brief The signature of `onStart`.
     *
     * It receives the parsed options and returns a future that is ready once the program has started.
     */
    using StartCallback = MoveOnlyFunction<Future<void>(const Options&)>;

    /**
     * @brief The signature of `onStop`.
     *
     * It returns a future that is ready once the program has stopped.
     */
    using StopCallback = MoveOnlyFunction<Future<void>()>;

    /**
     * @brief Create an application for the command line @p argv (AS-AP-001).
     *
     * @p argv holds the arguments in the `main` convention. They must stay valid for the lifetime of the object.
     *
     * @param argc The number of entries in @p argv.
     * @param argv The arguments in the `main` convention. They must stay valid for the lifetime of the object.
     */
    Application(int argc, const char** argv);

    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;
    Application(Application&&) = delete;
    Application& operator=(Application&&) = delete;

    /**
     * @brief Sets the text that the usage shows.
     *
     * Contract violation after `run()` started (AS-AP-002).
     */
    void setDescription(std::string_view text);

    /**
     * @brief Sets the text that `--version` prints.
     *
     * Contract violation after `run()` started (AS-AP-002).
     */
    void setVersion(std::string_view text);

    /**
     * @brief Sets how long the future of `onStop` may take.
     *
     * Without it, or with zero or less, the wait is unlimited (AS-AP-016). Contract violation after `run()` started
     * (AS-AP-002).
     */
    void setStopTimeout(std::chrono::milliseconds timeout);

    /**
     * @brief The options to declare before `run()`.
     *
     * Contract violation after `run()` started (AS-AP-002).
     */
    [[nodiscard]] Options& options();

    /**
     * @brief Sets the start step (AS-AP-003).
     *
     * Once only; a second call, or a call after `run()` started, is a contract violation.
     *
     * @tparam F Invocable with `const Options&`, returning `Future<void>`.
     */
    template<typename F>
        requires std::invocable<F&, const Options&> && std::same_as<std::invoke_result_t<F&, const Options&>, Future<void>>
    void onStart(F&& f)
    {
        setOnStart(StartCallback{std::forward<F>(f)});
    }

    /**
     * @brief Sets the stop step (AS-AP-003).
     *
     * Once only; a second call, or a call after `run()` started, is a contract violation.
     *
     * @tparam F Invocable without arguments, returning `Future<void>`.
     */
    template<typename F>
        requires std::invocable<F&> && std::same_as<std::invoke_result_t<F&>, Future<void>>
    void onStop(F&& f)
    {
        setOnStop(StopCallback{std::forward<F>(f)});
    }

    /**
     * @brief Request the stop of the application (AS-AP-010).
     *
     * Any thread. The first call starts the stop, and every later call has no effect and is logged at Info, so the exit
     * code of the first call wins. A stop before `onStart`'s future is ready is held until it is (AS-AP-012). Calling
     * this before `run()` is a contract violation. After `run()` has returned it logs at Info and returns (AS-AP-010).
     *
     * @param exitCode The value `run()` returns.
     */
    void stop(int exitCode);

    /**
     * @brief Run the application: block until it has stopped, and return its exit code (AS-AP-005).
     *
     * In this order, `run()`: processes the built-in options and parses the command line, which ends `run()` at once
     * with `ExitCode::Success` for `--help` and `--version`, and with `ExitCode::Failure` for a bad command line, before
     * any runtime starts (AS-AP-006 to AS-AP-009); closes the configuration; starts a runtime generation with the default
     * factory, which makes the calling thread the main thread; installs the termination handlers if the executor of the
     * main thread is a `SignalCapable` (a `SIGINT` or `SIGTERM` then calls `stop(ExitCode::Success)` and is logged at
     * Info, AS-AP-014), or logs a warning and installs none (AS-AP-015); posts `onStart`; and runs the executor. Without
     * an `onStart` the runtime still starts, then the application logs an error and `run()` returns `ExitCode::Failure`
     * without calling `onStop` (AS-AP-004).
     *
     * After the executor has stopped, `run()` removes the handlers, destroys the context, ends the runtime generation,
     * and returns the exit code of the first `stop()`. It does the same when a task throws on the main thread: the
     * exception reaches the executor's exception handler and then leaves `run()`, which does not catch it
     * (AS-AP-019).
     *
     * Starting `run()` while a runtime generation is active, also one that `Executor::thisThread()` started implicitly,
     * is a contract violation (AS-RT-005, AS-RT-012). So is a second call of `run()` on the same object, including after
     * `--help`, `--version` or a command-line error.
     *
     * @return The exit code.
     */
    [[nodiscard]] int run();

    /**
     * @brief The context on the main-thread executor.
     *
     * Valid from the moment `run()` has started the runtime generation until `run()` returns; calling it at any other
     * time is a contract violation (AS-AP-017).
     */
    [[nodiscard]] Context& context();

private:
    friend struct detail::ApplicationAccess;

    void setOnStart(StartCallback f);
    void setOnStop(StopCallback f);
    void assertConfigurable(const char* what) const;

    int m_argc;
    const char** m_argv;
    std::string m_description;
    std::string m_version;
    std::chrono::milliseconds m_stopTimeout{0};
    Options m_options;
    StartCallback m_onStart;
    StopCallback m_onStop;

    std::atomic<bool> m_ranOnce{false}; ///< Set when `run()` started, and never cleared.
    std::mutex m_coreMutex;             ///< Guards `m_core`, so that `stop()` never meets a core that is being destroyed.
    detail::ApplicationCore* m_core = nullptr;
};

} // namespace as
