// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/application.h"
#include "as/app/detail/application_access.h"
#include "as/app/detail/application_core.h"
#include "as/app/exit_code.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/log/log.h"
#include "as/testing/fixture.h"
#include "as/testing/test_executor.h"
#include "recording_executor.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

using as::Application;
using as::detail::ApplicationAccess;
using as::detail::ApplicationCore;

// AS-AP-001
static_assert(!std::is_copy_constructible_v<Application>);
static_assert(!std::is_copy_assignable_v<Application>);
static_assert(!std::is_move_constructible_v<Application>);
static_assert(!std::is_move_assignable_v<Application>);

// AS-AP-018
static_assert(as::ExitCode::Success == 0);
static_assert(as::ExitCode::Failure == 1);
static_assert(as::ExitCode::StopTimeout == 124);

class ApplicationTest : public as::testing::Test
{
protected:
    void SetUp() override
    {
        as::testing::Test::SetUp();
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::testing_support::installStderrTestSink();
        m_executor = std::make_shared<as::testing_support::RecordingExecutor>(as::Executor::thisThread());
    }

    void TearDown() override
    {
        as::log::setSink(nullptr);
        as::testing::Test::TearDown();
    }

    /// What `run()` will do with the application, minus the runtime and the signals.
    void startCore(Application& app)
    {
        ApplicationAccess::beginRun(app);
        m_core = std::make_unique<ApplicationCore>(m_executor, ApplicationAccess::parsedOptions(app), ApplicationAccess::takeOnStart(app),
                                                   ApplicationAccess::takeOnStop(app), ApplicationAccess::stopTimeout(app));
        ApplicationAccess::attach(app, *m_core);
        m_core->start();
        as::testing::processEvents();
    }

    void endCore(Application& app)
    {
        ApplicationAccess::detach(app);
        m_core.reset();
    }

    std::array<const char*, 1> m_argvStorage{"program"};
    const char** m_argv = m_argvStorage.data();
    std::shared_ptr<as::testing_support::RecordingExecutor> m_executor;
    std::unique_ptr<ApplicationCore> m_core;
};

using ApplicationDeathTest = ApplicationTest;

// The death-test macros expand to deep branches.
// NOLINTBEGIN(readability-function-cognitive-complexity)

// AS-AP-002
TEST_F(ApplicationTest, Given_Application_When_ConfiguredBeforeRun_Then_NothingIsRejected)
{
    Application app{1, m_argv};

    app.setDescription("A program");
    app.setVersion("1.2.3");
    app.setStopTimeout(3s);
    app.options().add<int>("port", "the port");
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    app.onStop([] { return as::Future<void>{}; });

    SUCCEED();
}

// AS-AP-005, AS-AP-007: the facade gives the built-in step its version text, command line and user options.
TEST_F(ApplicationTest, Given_VersionAndOptions_When_BuiltinsProcessed_Then_VersionIsPrintedAndUserOptionsParsed)
{
    std::array<const char*, 3> version{"program", "--version", "--port=80"};
    Application app{static_cast<int>(version.size()), version.data()};
    app.setVersion("demo 9.9");
    app.options().add<int>("port", "the port");
    std::ostringstream out;
    std::ostringstream err;

    EXPECT_EQ(ApplicationAccess::processBuiltins(app, out, err, [](std::string_view) { return std::nullopt; }), as::ExitCode::Success);
    EXPECT_EQ(out.str(), "demo 9.9\n");
    EXPECT_EQ(ApplicationAccess::parsedOptions(app).value<int>("port", 0), 80);
}

// AS-AP-005, AS-AP-009
TEST_F(ApplicationTest, Given_BadCommandLine_When_BuiltinsProcessed_Then_FailureAndNoCoreIsNeeded)
{
    std::array<const char*, 2> bad{"program", "--nope"};
    Application app{static_cast<int>(bad.size()), bad.data()};
    std::ostringstream out;
    std::ostringstream err;

    EXPECT_EQ(ApplicationAccess::processBuiltins(app, out, err, [](std::string_view) { return std::nullopt; }), as::ExitCode::Failure);
    EXPECT_FALSE(err.str().empty());
}

// AS-AP-002
TEST_F(ApplicationDeathTest, Given_RunStarted_When_ConfiguredAgain_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};
    ApplicationAccess::beginRun(app);

    EXPECT_DEATH(app.setDescription("x"), "setDescription");
    EXPECT_DEATH(app.setVersion("x"), "setVersion");
    EXPECT_DEATH(app.setStopTimeout(1s), "setStopTimeout");
    EXPECT_DEATH(std::ignore = app.options(), "options");
}

// AS-AP-003
TEST_F(ApplicationDeathTest, Given_OnStartAlreadySet_When_SetAgain_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};
    app.onStart([](const as::Options&) { return as::Future<void>{}; });

    EXPECT_DEATH(app.onStart([](const as::Options&) { return as::Future<void>{}; }), "onStart");
}

// AS-AP-003
TEST_F(ApplicationDeathTest, Given_OnStopAlreadySet_When_SetAgain_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};
    app.onStop([] { return as::Future<void>{}; });

    EXPECT_DEATH(app.onStop([] { return as::Future<void>{}; }), "onStop");
}

// AS-AP-003
TEST_F(ApplicationDeathTest, Given_RunStarted_When_OnStartIsSet_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};
    ApplicationAccess::beginRun(app);

    EXPECT_DEATH(app.onStart([](const as::Options&) { return as::Future<void>{}; }), "onStart");
    EXPECT_DEATH(app.onStop([] { return as::Future<void>{}; }), "onStop");
}

// AS-AP-010
TEST_F(ApplicationDeathTest, Given_RunNotStarted_When_Stopped_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};

    EXPECT_DEATH(app.stop(0), "before run");
}

// AS-AP-010, AS-AP-011
TEST_F(ApplicationTest, Given_RunningApplication_When_StoppedThroughTheFacade_Then_OnStopRunsAndTheExecutorStops)
{
    Application app{1, m_argv};
    int stopCalls = 0;
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    app.onStop([&stopCalls] {
        ++stopCalls;
        return as::Future<void>{};
    });
    startCore(app);

    app.stop(5);
    app.stop(6);
    as::testing::processEvents();

    EXPECT_EQ(stopCalls, 1);
    EXPECT_EQ(m_executor->stops(), std::vector<int>{5});
    endCore(app);
}

// AS-AP-010
TEST_F(ApplicationTest, Given_RunHasReturned_When_StoppedLate_Then_ItIsIgnored)
{
    Application app{1, m_argv};
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    startCore(app);
    endCore(app);

    app.stop(1); // a signal that arrives while run() returns must not crash

    EXPECT_TRUE(m_executor->stops().empty());
}

// AS-AP-017
TEST_F(ApplicationTest, Given_RunningApplication_When_ContextIsRequested_Then_ItRunsOnTheExecutorOfTheApplication)
{
    Application app{1, m_argv};
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    startCore(app);

    bool ran = false;
    app.context().post([&ran] { ran = true; });
    as::testing::processEvents();

    EXPECT_TRUE(ran);
    endCore(app);
}

// AS-AP-017
TEST_F(ApplicationDeathTest, Given_NoRunningApplication_When_ContextIsRequested_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};

    EXPECT_DEATH(std::ignore = app.context(), "run\\(\\) is running");
}

// AS-AP-017
TEST_F(ApplicationDeathTest, Given_RunHasReturned_When_ContextIsRequested_Then_ItIsAContractViolation)
{
    Application app{1, m_argv};
    app.onStart([](const as::Options&) { return as::Future<void>{}; });
    startCore(app);
    endCore(app);

    EXPECT_DEATH(std::ignore = app.context(), "run\\(\\) is running");
}

// NOLINTEND(readability-function-cognitive-complexity)

} // namespace
