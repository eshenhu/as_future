// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// Application::run() over the real runtime: the default factory (AsioExecutor), real signals, and helper threads that
// are ordered with latches and a log sink that can be waited on. Nothing here sleeps. The logic of the start and stop is
// covered with a TestExecutor in application_core_test.cpp and application_test.cpp.

#include "as/app/application.h"
#include "as/app/detail/application_access.h"
#include "as/app/exit_code.h"
#include "as/event_loop.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/log/log.h"
#include "as/promise.h"
#include "as/runtime.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <latch>
#include <memory>
#include <mutex>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

namespace {

using namespace std::chrono_literals;

using as::Application;
using as::detail::ApplicationAccess;

/// How long a helper thread waits for something that must happen. A failure to arrive fails the test instead of hanging it.
constexpr auto waitLimit = 20s;

/// A log sink that keeps what it receives, and lets a thread wait until a message has been logged.
class GatedSink final : public as::log::Sink
{
public:
    void write(const as::log::Context& /*context*/, as::log::Level level, const std::source_location& /*location*/,
               std::string_view message) override
    {
        {
            const std::scoped_lock lock{m_mutex};
            m_messages.emplace_back(level, std::string{message});
        }
        m_changed.notify_all();
    }

    [[nodiscard]] bool has(as::log::Level level, std::string_view fragment) const
    {
        const std::scoped_lock lock{m_mutex};
        return contains(level, fragment);
    }

    /// Blocks until a message of @p level that contains @p fragment has been logged. False after waitLimit.
    [[nodiscard]] bool waitFor(as::log::Level level, std::string_view fragment)
    {
        std::unique_lock lock{m_mutex};
        return m_changed.wait_for(lock, waitLimit, [&] { return contains(level, fragment); });
    }

private:
    [[nodiscard]] bool contains(as::log::Level level, std::string_view fragment) const
    {
        return std::ranges::any_of(
            m_messages, [&](const auto& message) { return message.first == level && message.second.find(fragment) != std::string::npos; });
    }

    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<std::pair<as::log::Level, std::string>> m_messages;
};

extern "C" void previousHandler(int /*signal*/) {}

/// Installs `previousHandler` as the disposition of a signal, as "what the process had before run()", and puts back what
/// was there before the test.
class PreviousDisposition
{
public:
    explicit PreviousDisposition(int signal)
        : m_signal{signal}
    {
        struct sigaction action = {};
        action.sa_handler = &previousHandler;
        sigemptyset(&action.sa_mask);
        sigaction(m_signal, &action, &m_saved);
    }
    PreviousDisposition(const PreviousDisposition&) = delete;
    PreviousDisposition& operator=(const PreviousDisposition&) = delete;
    PreviousDisposition(PreviousDisposition&&) = delete;
    PreviousDisposition& operator=(PreviousDisposition&&) = delete;
    ~PreviousDisposition()
    {
        sigaction(m_signal, &m_saved, nullptr);
    }

    /// True while the disposition of the signal is `previousHandler`: nothing replaced it, or it was restored.
    [[nodiscard]] bool isCurrent() const
    {
        struct sigaction current = {};
        sigaction(m_signal, nullptr, &current);
        return current.sa_handler == &previousHandler;
    }

private:
    int m_signal;
    struct sigaction m_saved = {};
};

// TEST declares a class named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

class ApplicationRunTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::Runtime::terminate();
        m_sink = std::make_shared<GatedSink>();
        as::log::setSink(m_sink);
    }

    void TearDown() override
    {
        m_helper.reset();
        as::Runtime::terminate();
        as::log::setSink(nullptr);
    }

    /// True if a generation can be started now, which is so when `run()` has ended the one it started.
    [[nodiscard]] static bool canStartGeneration()
    {
        as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());
        as::Runtime::terminate();
        return true;
    }

    std::array<const char*, 1> m_argvStorage{"program"};
    const char** m_argv = m_argvStorage.data();
    std::shared_ptr<GatedSink> m_sink;
    std::optional<std::jthread> m_helper; ///< Joined in TearDown, or by the test.
};

class ApplicationRunDeathTest : public ApplicationRunTest
{
protected:
    void SetUp() override
    {
        ApplicationRunTest::SetUp();
        as::testing_support::installStderrTestSink(); // the abort message must reach stderr, whatever the log backend is
    }
};

// AS-AP-005, AS-AP-004: a stop from another thread ends run() with its exit code, and run() leaves the process as it was.
TEST_F(ApplicationRunTest, Given_RunningApplication_When_StoppedFromAHelperThread_Then_RunReturnsTheExitCodeAndCleansUp)
{
    const PreviousDisposition previous{SIGTERM};
    Application app{1, m_argv};
    std::latch started{1};
    std::atomic<int> stopCalls{0};
    app.onStart([&](const as::Options&) {
        started.count_down();
        return as::Future<void>{};
    });
    app.onStop([&] {
        ++stopCalls;
        return as::Future<void>{};
    });
    m_helper.emplace([&] {
        started.wait();
        app.stop(as::ExitCode::Success);
    });

    const int exitCode = app.run();
    m_helper.reset();

    EXPECT_EQ(exitCode, 0);
    EXPECT_EQ(stopCalls.load(), 1);
    EXPECT_TRUE(previous.isCurrent()) << "run() left a signal handler behind";
    EXPECT_TRUE(canStartGeneration()) << "run() did not end its runtime generation";
}

// AS-AP-005, AS-AP-010: the exit code of stop() is the one run() returns.
TEST_F(ApplicationRunTest, Given_RunningApplication_When_StoppedWithAnExitCode_Then_RunReturnsIt)
{
    Application app{1, m_argv};
    std::latch started{1};
    app.onStart([&](const as::Options&) {
        started.count_down();
        return as::Future<void>{};
    });
    m_helper.emplace([&] {
        started.wait();
        app.stop(42);
    });

    EXPECT_EQ(app.run(), 42);
}

// AS-AP-014, AS-AP-005: a real SIGTERM or SIGINT calls stop(Success): onStop runs and run() returns 0.
class ApplicationRunSignalTest : public ApplicationRunTest, public ::testing::WithParamInterface<std::pair<int, const char*>>
{};

TEST_P(ApplicationRunSignalTest, Given_RunningApplication_When_SignalRaised_Then_OnStopRunsAndRunReturnsSuccess)
{
    const auto [signal, name] = GetParam();
    const PreviousDisposition previous{signal};
    Application app{1, m_argv};
    std::latch started{1};
    std::atomic<int> stopCalls{0};
    app.onStart([&](const as::Options&) {
        started.count_down();
        return as::Future<void>{};
    });
    app.onStop([&] {
        ++stopCalls;
        return as::Future<void>{};
    });
    m_helper.emplace([&] {
        started.wait();
        std::ignore = std::raise(signal);
    });

    const int exitCode = app.run();
    m_helper.reset();

    EXPECT_EQ(exitCode, as::ExitCode::Success);
    EXPECT_EQ(stopCalls.load(), 1);
    EXPECT_TRUE(m_sink->has(as::log::Level::Info, "Termination request"));
    EXPECT_TRUE(m_sink->has(as::log::Level::Info, name));
    EXPECT_TRUE(previous.isCurrent());
    EXPECT_TRUE(canStartGeneration());
}

INSTANTIATE_TEST_SUITE_P(Signals, ApplicationRunSignalTest, ::testing::Values(std::pair{SIGTERM, "SIGTERM"}, std::pair{SIGINT, "SIGINT"}),
                         [](const auto& paramInfo) { return std::string{paramInfo.param.second}; });

// AS-AP-012, AS-AP-014: a real SIGTERM during a pending onStart is held until onStart's future is ready.
TEST_F(ApplicationRunTest, Given_PendingOnStart_When_SigtermRaised_Then_OnStopWaitsForOnStart)
{
    const PreviousDisposition previous{SIGTERM};
    Application app{1, m_argv};
    std::latch started{1};
    std::atomic<int> stopCalls{0};
    std::atomic<int> stopCallsWhenStartFulfilled{-1};
    as::Promise<void> startPromise;
    app.onStart([&](const as::Options&) {
        started.count_down();
        return startPromise.future();
    });
    app.onStop([&] {
        ++stopCalls;
        return as::Future<void>{};
    });
    m_helper.emplace([&] {
        started.wait();
        std::ignore = std::raise(SIGTERM);
        // The request has reached the application once it is logged. onStart is still pending, so the stop is held.
        ASSERT_TRUE(m_sink->waitFor(as::log::Level::Info, "Termination request"));
        stopCallsWhenStartFulfilled = stopCalls.load();
        startPromise.fulfill();
    });

    const int exitCode = app.run();
    m_helper.reset();

    EXPECT_EQ(stopCallsWhenStartFulfilled.load(), 0);
    EXPECT_EQ(stopCalls.load(), 1);
    EXPECT_EQ(exitCode, as::ExitCode::Success);
}

// AS-AP-010, AS-AP-014: a second SIGTERM while onStop runs has no effect, and is logged.
TEST_F(ApplicationRunTest, Given_StopInProgress_When_SecondSigtermRaised_Then_ItIsIgnored)
{
    const PreviousDisposition previous{SIGTERM};
    Application app{1, m_argv};
    std::latch started{1};
    std::latch stopEntered{1};
    std::atomic<int> stopCalls{0};
    as::Promise<void> stopPromise;
    app.onStart([&](const as::Options&) {
        started.count_down();
        return as::Future<void>{};
    });
    app.onStop([&] {
        ++stopCalls;
        stopEntered.count_down();
        return stopPromise.future();
    });
    m_helper.emplace([&] {
        started.wait();
        std::ignore = std::raise(SIGTERM);
        stopEntered.wait();
        std::ignore = std::raise(SIGTERM);
        ASSERT_TRUE(m_sink->waitFor(as::log::Level::Info, "ignored"));
        stopPromise.fulfill();
    });

    const int exitCode = app.run();
    m_helper.reset();

    EXPECT_EQ(stopCalls.load(), 1);
    EXPECT_EQ(exitCode, as::ExitCode::Success);
}

// AS-AP-015: an executor without signal support gets a warning and no handler. The seam is the runtime factory that
// ApplicationAccess::run takes: Application::run() itself always uses the default factory, which is AsioExecutor.
TEST_F(ApplicationRunTest, Given_ExecutorWithoutSignalSupport_When_Run_Then_WarnsAndInstallsNoHandler)
{
    const PreviousDisposition previous{SIGTERM};
    Application app{1, m_argv};
    std::latch started{1};
    std::atomic<bool> handlerInstalledDuringRun{true};
    app.onStart([&](const as::Options&) {
        handlerInstalledDuringRun = !previous.isCurrent();
        started.count_down();
        return as::Future<void>{};
    });
    m_helper.emplace([&] {
        started.wait();
        app.stop(as::ExitCode::Success);
    });

    const int exitCode = ApplicationAccess::run(app, std::make_unique<as::EventLoopFactory>());
    m_helper.reset();

    EXPECT_EQ(exitCode, as::ExitCode::Success);
    EXPECT_FALSE(handlerInstalledDuringRun.load());
    EXPECT_TRUE(m_sink->has(as::log::Level::Warn, "no signal support"));
    EXPECT_TRUE(previous.isCurrent());
    EXPECT_TRUE(canStartGeneration());
}

// AS-AP-005, AS-AP-014: while run() runs, the handlers are installed, and they are the ones of the application.
TEST_F(ApplicationRunTest, Given_SignalCapableExecutor_When_Run_Then_HandlersAreInstalledOnlyWhileRunning)
{
    const PreviousDisposition previous{SIGTERM};
    Application app{1, m_argv};
    std::atomic<bool> installedDuringRun{false};
    app.onStart([&](const as::Options&) {
        installedDuringRun = !previous.isCurrent();
        app.stop(as::ExitCode::Success);
        return as::Future<void>{};
    });

    EXPECT_EQ(app.run(), as::ExitCode::Success);

    EXPECT_TRUE(installedDuringRun.load());
    EXPECT_FALSE(m_sink->has(as::log::Level::Warn, "no signal support"));
    EXPECT_TRUE(previous.isCurrent());
}

// AS-AP-019, AS-AP-005: a task that throws on the main thread leaves run(), and run() still cleans up.
TEST_F(ApplicationRunTest, Given_OnStartThrows_When_Run_Then_ExceptionPropagatesAndRunCleansUp)
{
    const PreviousDisposition previous{SIGTERM};
    Application app{1, m_argv};
    std::atomic<bool> installedDuringRun{false};
    app.onStart([&](const as::Options&) -> as::Future<void> {
        installedDuringRun = !previous.isCurrent();
        throw std::runtime_error{"boom"};
    });

    EXPECT_THROW(std::ignore = app.run(), std::runtime_error);

    EXPECT_TRUE(installedDuringRun.load());
    EXPECT_TRUE(previous.isCurrent()) << "the handlers outlived run()";
    EXPECT_TRUE(canStartGeneration()) << "the runtime generation outlived run()";
    app.stop(1); // the core is gone: logged and ignored, no abort
    EXPECT_TRUE(m_sink->has(as::log::Level::Info, "not running"));
}

// AS-AP-004, AS-AP-005: without onStart, run() logs an error and returns Failure.
TEST_F(ApplicationRunTest, Given_NoOnStart_When_Run_Then_ErrorAndFailure)
{
    Application app{1, m_argv};

    EXPECT_EQ(app.run(), as::ExitCode::Failure);

    EXPECT_TRUE(m_sink->has(as::log::Level::Error, "onStart"));
    EXPECT_TRUE(canStartGeneration());
}

// AS-AP-005, AS-AP-007, AS-AP-009: --version and a bad command line return before any runtime starts.
TEST_F(ApplicationRunTest, Given_VersionOrBadCommandLine_When_Run_Then_ItReturnsBeforeAnyRuntimeStarts)
{
    std::array<const char*, 2> version{"program", "--version"};
    Application versionApp{static_cast<int>(version.size()), version.data()};
    versionApp.setVersion("demo 1.0");
    std::array<const char*, 2> bad{"program", "--nope"};
    Application badApp{static_cast<int>(bad.size()), bad.data()};
    bool startCalled = false;
    versionApp.onStart([&](const as::Options&) {
        startCalled = true;
        return as::Future<void>{};
    });

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const int versionCode = versionApp.run();
    const int badCode = badApp.run();
    std::ignore = testing::internal::GetCapturedStdout();
    std::ignore = testing::internal::GetCapturedStderr();

    EXPECT_EQ(versionCode, as::ExitCode::Success);
    EXPECT_EQ(badCode, as::ExitCode::Failure);
    EXPECT_FALSE(startCalled);
    // No generation is active, so one can be started: initialize() would abort otherwise (AS-RT-005).
    EXPECT_TRUE(canStartGeneration());
}

// AS-AP-017: the context is valid in run(), and not after it.
TEST_F(ApplicationRunDeathTest, Given_FinishedRun_When_ContextIsRequested_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};
    app.onStart([&](const as::Options&) {
        app.stop(as::ExitCode::Success);
        return as::Future<void>{};
    });

    EXPECT_DEATH(
        {
            std::ignore = app.run();
            std::ignore = app.context();
        },
        "only valid while run\\(\\) is running");
}

// AS-AP-005, AS-RT-005: a generation that is already active is a contract violation, and the message names it.
TEST_F(ApplicationRunDeathTest, Given_ActiveGeneration_When_Run_Then_ItAbortsNamingTheCause)
{
    Application app{1, m_argv};
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    as::Runtime::initialize(std::make_unique<as::EventLoopFactory>());

    EXPECT_DEATH(std::ignore = app.run(), "called while a generation is active");
}

// AS-AP-005, AS-RT-012: the same for a generation that an earlier Executor::thisThread() started implicitly.
TEST_F(ApplicationRunDeathTest, Given_ImplicitGeneration_When_Run_Then_ItAbortsNamingTheCause)
{
    Application app{1, m_argv};
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    std::ignore = as::Executor::thisThread();

    EXPECT_DEATH(std::ignore = app.run(), "implicitly with the default factory");
}

// AS-AP-005, AS-AP-002: run() after a previous run() on the same object is a contract violation.
TEST_F(ApplicationRunDeathTest, Given_FinishedRun_When_RunAgain_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};

    EXPECT_DEATH(
        {
            std::ignore = app.run(); // no onStart: returns Failure
            std::ignore = app.run();
        },
        "run\\(\\) called twice");
}

// AS-AP-005: a second run() after --help is a contract violation.
TEST_F(ApplicationRunDeathTest, Given_Help_When_RunAgain_Then_ItIsAContractViolation)
{
    std::array<const char*, 2> argv{"program", "--help"};
    Application app{static_cast<int>(argv.size()), argv.data()};

    EXPECT_DEATH(
        {
            std::ignore = app.run();
            std::ignore = app.run();
        },
        "run\\(\\) called twice");
}

// AS-AP-005: a second run() after --version is a contract violation.
TEST_F(ApplicationRunDeathTest, Given_Version_When_RunAgain_Then_ItIsAContractViolation)
{
    std::array<const char*, 2> argv{"program", "--version"};
    Application app{static_cast<int>(argv.size()), argv.data()};
    app.setVersion("demo 1.0");

    EXPECT_DEATH(
        {
            std::ignore = app.run();
            std::ignore = app.run();
        },
        "run\\(\\) called twice");
}

// AS-AP-005: a second run() after a command-line error is a contract violation.
TEST_F(ApplicationRunDeathTest, Given_CommandLineError_When_RunAgain_Then_ItIsAContractViolation)
{
    std::array<const char*, 2> argv{"program", "--nope"};
    Application app{static_cast<int>(argv.size()), argv.data()};

    EXPECT_DEATH(
        {
            std::ignore = app.run();
            std::ignore = app.run();
        },
        "run\\(\\) called twice");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
