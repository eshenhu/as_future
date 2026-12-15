// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/detail/application_core.h"
#include "as/app/exit_code.h"
#include "as/app/options.h"
#include "as/executor.h"
#include "as/future.h"
#include "as/log/log.h"
#include "as/promise.h"
#include "as/testing/fixture.h"
#include "as/testing/test_executor.h"
#include "recording_executor.h"
#include "recording_sink.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

using as::ExitCode;
using as::detail::ApplicationCore;

/// Drives an `ApplicationCore` with the test executor and its virtual clock. The core runs on a `RecordingExecutor`, so
/// the test reads the exit code the core asked the executor to stop with.
class ApplicationCoreTest : public as::testing::Test
{
protected:
    void SetUp() override
    {
        as::testing::Test::SetUp();
        m_sink = std::make_shared<as::testing_support::RecordingSink>();
        as::log::setSink(m_sink);
        as::log::defaultContext().setLevel(as::log::Level::Info);
        m_executor = std::make_shared<as::testing_support::RecordingExecutor>(as::Executor::thisThread());
    }

    void TearDown() override
    {
        m_core.reset();
        as::log::setSink(nullptr);
        as::testing::Test::TearDown();
    }

    /// Builds the core from what the test set up. Call it once.
    void makeCore(std::chrono::milliseconds stopTimeout = 0ms)
    {
        m_core = std::make_unique<ApplicationCore>(m_executor, m_options, std::move(m_onStart), std::move(m_onStop), stopTimeout);
    }

    void startAndRun()
    {
        m_core->start();
        as::testing::processEvents();
    }

    [[nodiscard]] std::vector<int> stops() const
    {
        return m_executor->stops();
    }

    [[nodiscard]] bool logged(as::log::Level level, const std::string& fragment) const
    {
        const auto messages = m_sink->messages();
        return std::ranges::any_of(
            messages, [&](const auto& message) { return message.level == level && message.text.find(fragment) != std::string::npos; });
    }

    as::Options m_options;
    std::shared_ptr<as::testing_support::RecordingExecutor> m_executor;
    std::shared_ptr<as::testing_support::RecordingSink> m_sink;
    ApplicationCore::StartCallback m_onStart;
    ApplicationCore::StopCallback m_onStop;
    std::unique_ptr<ApplicationCore> m_core;
    int m_startCalls = 0;
    int m_stopCalls = 0;
    as::Promise<void> m_startPromise;
    as::Promise<void> m_stopPromise;

    /// An `onStart` whose future the test fulfills (or drops) through `m_startPromise`.
    void pendingStart()
    {
        m_onStart = [this](const as::Options&) {
            ++m_startCalls;
            m_startPromise = as::Promise<void>{};
            return m_startPromise.future();
        };
    }

    /// An `onStart` that is ready at once.
    void readyStart()
    {
        m_onStart = [this](const as::Options&) {
            ++m_startCalls;
            return as::Future<void>{};
        };
    }

    /// An `onStop` whose future the test fulfills through `m_stopPromise`.
    void pendingStop()
    {
        m_onStop = [this] {
            ++m_stopCalls;
            m_stopPromise = as::Promise<void>{};
            return m_stopPromise.future();
        };
    }

    void readyStop()
    {
        m_onStop = [this] {
            ++m_stopCalls;
            return as::Future<void>{};
        };
    }
};

using ApplicationCoreDeathTest = ApplicationCoreTest;

// The death-test macros expand to deep branches.
// NOLINTBEGIN(readability-function-cognitive-complexity)

// AS-AP-003
TEST_F(ApplicationCoreTest, Given_Core_When_Started_Then_OnStartRunsOnTheExecutorWithTheOptions)
{
    const as::Options* received = nullptr;
    bool onExecutorThread = false;
    m_onStart = [&](const as::Options& options) {
        ++m_startCalls;
        received = &options;
        onExecutorThread = as::Executor::thisThread()->isThisThread();
        return as::Future<void>{};
    };
    makeCore();

    m_core->start();
    EXPECT_EQ(m_startCalls, 0) << "start() must not call onStart inline";
    as::testing::processEvents();

    EXPECT_EQ(m_startCalls, 1);
    EXPECT_EQ(received, &m_options);
    EXPECT_TRUE(onExecutorThread);
    EXPECT_TRUE(stops().empty()) << "the application keeps running until it is stopped";
}

// AS-AP-011
TEST_F(ApplicationCoreTest, Given_RunningApplication_When_Stopped_Then_OnStopRunsOnceAndTheExecutorStopsWithTheExitCode)
{
    readyStart();
    bool onExecutorThread = false;
    m_onStop = [&] {
        ++m_stopCalls;
        onExecutorThread = as::Executor::thisThread()->isThisThread();
        return as::Future<void>{};
    };
    makeCore();
    startAndRun();

    m_core->stop(3);
    EXPECT_EQ(m_stopCalls, 0) << "stop() must not call onStop inline";
    as::testing::processEvents();

    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_TRUE(onExecutorThread);
    EXPECT_EQ(stops(), std::vector<int>{3});
}

// AS-AP-011
TEST_F(ApplicationCoreTest, Given_NoOnStop_When_Stopped_Then_TheExecutorStopsAtOnce)
{
    readyStart();
    makeCore();
    startAndRun();

    m_core->stop(ExitCode::Success);
    as::testing::processEvents();

    EXPECT_EQ(stops(), std::vector<int>{ExitCode::Success});
}

// AS-AP-011
TEST_F(ApplicationCoreTest, Given_PendingOnStopFuture_When_ItBecomesReady_Then_TheExecutorStopsWithTheExitCode)
{
    readyStart();
    pendingStop();
    makeCore();
    startAndRun();

    m_core->stop(7);
    as::testing::processEvents();
    ASSERT_EQ(m_stopCalls, 1);
    EXPECT_TRUE(stops().empty()) << "the executor keeps running while onStop is pending";

    m_stopPromise.fulfill();
    as::testing::processEvents();

    EXPECT_EQ(stops(), std::vector<int>{7});
}

// AS-AP-010
TEST_F(ApplicationCoreTest, Given_StopRequested_When_StoppedAgain_Then_TheFirstExitCodeWinsAndTheLaterCallIsLoggedAtInfo)
{
    readyStart();
    pendingStop();
    makeCore();
    startAndRun();

    m_core->stop(2);
    m_core->stop(9);
    as::testing::processEvents();
    m_core->stop(11); // also after onStop was called
    m_stopPromise.fulfill();
    as::testing::processEvents();
    m_core->stop(13); // also after the executor was stopped

    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_EQ(stops(), std::vector<int>{2});
    const auto infos = std::ranges::count_if(m_sink->messages(), [](const auto& message) {
        return message.level == as::log::Level::Info && message.text.find("stop") != std::string::npos;
    });
    EXPECT_EQ(infos, 3);
}

// AS-AP-010
TEST_F(ApplicationCoreTest, Given_StopsFromSeveralThreads_When_Processed_Then_OneExitCodeWinsAndOnStopRunsOnce)
{
    readyStart();
    readyStop();
    makeCore();
    startAndRun();

    std::vector<std::thread> threads;
    threads.reserve(4);
    for (int code = 10; code < 14; ++code) {
        threads.emplace_back([this, code] { m_core->stop(code); });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    as::testing::processEvents();

    EXPECT_EQ(m_stopCalls, 1);
    ASSERT_EQ(stops().size(), 1U);
    EXPECT_GE(stops().front(), 10);
    EXPECT_LE(stops().front(), 13);
}

// AS-AP-010
TEST_F(ApplicationCoreDeathTest, Given_CoreNotStarted_When_Stopped_Then_ItIsAContractViolation)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    as::testing_support::installStderrTestSink();
    readyStart();
    makeCore();

    EXPECT_DEATH(m_core->stop(0), "before");
}

// AS-AP-012
TEST_F(ApplicationCoreTest, Given_PendingOnStart_When_StopRequested_Then_OnStopWaitsForTheStartFuture)
{
    pendingStart();
    readyStop();
    makeCore();
    startAndRun();

    m_core->stop(4);
    as::testing::processEvents();
    EXPECT_EQ(m_stopCalls, 0) << "the stop is held while onStart is pending";
    EXPECT_TRUE(stops().empty());

    m_startPromise.fulfill();
    as::testing::processEvents();

    EXPECT_EQ(m_startCalls, 1) << "onStart is never interrupted or repeated";
    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_EQ(stops(), std::vector<int>{4});
}

// AS-AP-012
TEST_F(ApplicationCoreTest, Given_StopRequestedBeforeOnStartRan_When_Processed_Then_OnStopRunsAfterTheStartFuture)
{
    pendingStart();
    readyStop();
    makeCore();

    m_core->start();
    m_core->stop(5); // both are queued, and onStart has not been called yet
    as::testing::processEvents();
    EXPECT_EQ(m_startCalls, 1);
    EXPECT_EQ(m_stopCalls, 0);

    m_startPromise.fulfill();
    as::testing::processEvents();

    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_EQ(stops(), std::vector<int>{5});
}

// AS-AP-012, AS-AP-013
TEST_F(ApplicationCoreTest, Given_PendingOnStart_When_StopRequestedAndTheFutureBreaks_Then_OnStopRunsWithTheStopExitCode)
{
    pendingStart();
    readyStop();
    makeCore();
    startAndRun();

    m_core->stop(6);
    as::testing::processEvents();
    m_startPromise = as::Promise<void>{}; // drops the last promise, which breaks the future
    as::testing::processEvents();

    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_EQ(stops(), std::vector<int>{6});
}

// AS-AP-013
TEST_F(ApplicationCoreTest, Given_BrokenOnStartFuture_When_Processed_Then_ErrorIsLoggedOnStopRunsAndTheExitCodeIsFailure)
{
    pendingStart();
    readyStop();
    makeCore();
    startAndRun();

    m_startPromise = as::Promise<void>{};
    as::testing::processEvents();

    EXPECT_TRUE(logged(as::log::Level::Error, "onStart"));
    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_EQ(stops(), std::vector<int>{ExitCode::Failure});
}

// AS-AP-013
TEST_F(ApplicationCoreTest, Given_BrokenOnStartFuture_When_AnotherStopIsRequestedLater_Then_FailureWins)
{
    pendingStart();
    pendingStop();
    makeCore();
    startAndRun();

    m_startPromise = as::Promise<void>{};
    as::testing::processEvents();
    m_core->stop(8);
    m_stopPromise.fulfill();
    as::testing::processEvents();

    EXPECT_EQ(m_stopCalls, 1);
    EXPECT_EQ(stops(), std::vector<int>{ExitCode::Failure});
}

// AS-AP-013
TEST_F(ApplicationCoreTest, Given_BrokenOnStartFuture_When_NoOnStopIsSet_Then_TheExecutorStopsWithFailure)
{
    pendingStart();
    makeCore();
    startAndRun();

    m_startPromise = as::Promise<void>{};
    as::testing::processEvents();

    EXPECT_EQ(stops(), std::vector<int>{ExitCode::Failure});
}

// AS-AP-004
TEST_F(ApplicationCoreTest, Given_NoOnStart_When_Started_Then_ErrorIsLoggedAndTheExecutorStopsWithFailureWithoutOnStop)
{
    readyStop();
    makeCore();

    startAndRun();

    EXPECT_TRUE(logged(as::log::Level::Error, "onStart"));
    EXPECT_EQ(stops(), std::vector<int>{ExitCode::Failure});
    EXPECT_EQ(m_stopCalls, 0);
}

// AS-AP-016
TEST_F(ApplicationCoreTest, Given_StopTimeout_When_OnStopFutureStaysPending_Then_TheExecutorStopsWithStopTimeoutAtExpiry)
{
    readyStart();
    pendingStop();
    makeCore(5s);
    startAndRun();

    m_core->stop(ExitCode::Success);
    as::testing::processEvents(4999ms);
    EXPECT_TRUE(stops().empty());

    as::testing::processEvents(2ms);

    EXPECT_EQ(stops(), std::vector<int>{ExitCode::StopTimeout});
    EXPECT_TRUE(logged(as::log::Level::Error, "timeout"));
}

// AS-AP-016
TEST_F(ApplicationCoreTest, Given_StopTimeout_When_OnStopFutureIsReadyInTime_Then_NoTimeoutHappens)
{
    readyStart();
    pendingStop();
    makeCore(5s);
    startAndRun();

    m_core->stop(1);
    as::testing::processEvents(2s);
    m_stopPromise.fulfill();
    as::testing::processEvents(10s);

    EXPECT_EQ(stops(), std::vector<int>{1});
}

// AS-AP-016
TEST_F(ApplicationCoreTest, Given_StopTimeout_When_StopWasHeldDuringOnStart_Then_TheTimeoutStartsWhenOnStopIsCalled)
{
    pendingStart();
    pendingStop();
    makeCore(5s);
    startAndRun();

    m_core->stop(0);
    as::testing::processEvents(20s); // longer than the timeout, but onStop was not called yet
    EXPECT_TRUE(stops().empty());

    m_startPromise.fulfill();
    as::testing::processEvents(4s);
    EXPECT_TRUE(stops().empty());
    as::testing::processEvents(2s);

    EXPECT_EQ(stops(), std::vector<int>{ExitCode::StopTimeout});
}

// AS-AP-016
TEST_F(ApplicationCoreTest, Given_NoStopTimeout_When_OnStopFutureStaysPending_Then_TheWaitIsUnlimited)
{
    readyStart();
    pendingStop();
    makeCore();
    startAndRun();

    m_core->stop(0);
    as::testing::processEvents(24h);
    EXPECT_TRUE(stops().empty());

    m_stopPromise.fulfill();
    as::testing::processEvents();

    EXPECT_EQ(stops(), std::vector<int>{0});
}

// AS-AP-016
TEST_F(ApplicationCoreTest, Given_TimedOutStop_When_OnStopFutureBecomesReadyLater_Then_TheExecutorIsNotStoppedAgain)
{
    readyStart();
    pendingStop();
    makeCore(1s);
    startAndRun();

    m_core->stop(0);
    as::testing::processEvents(2s);
    m_stopPromise.fulfill();
    as::testing::processEvents(2s);

    EXPECT_EQ(stops(), std::vector<int>{ExitCode::StopTimeout});
}

// AS-AP-011
TEST_F(ApplicationCoreTest, Given_BrokenOnStopFuture_When_Processed_Then_ErrorIsLoggedAndTheExecutorStopsWithTheExitCode)
{
    readyStart();
    pendingStop();
    makeCore();
    startAndRun();

    m_core->stop(3);
    as::testing::processEvents();
    m_stopPromise = as::Promise<void>{};
    as::testing::processEvents();

    EXPECT_TRUE(logged(as::log::Level::Error, "onStop"));
    EXPECT_EQ(stops(), std::vector<int>{3});
}

// AS-AP-019
TEST_F(ApplicationCoreTest, Given_OnStartThatThrows_When_Processed_Then_TheExceptionReachesTheExecutorExceptionHandler)
{
    std::string caught;
    m_executor->setExceptionHandler([&caught](const std::exception_ptr& exception) {
        try {
            std::rethrow_exception(exception);
        } catch (const std::exception& e) {
            caught = e.what();
        }
    });
    m_onStart = [](const as::Options&) -> as::Future<void> { throw std::runtime_error{"boom"}; };
    makeCore();

    startAndRun();

    EXPECT_EQ(caught, "boom");
}

// AS-AP-012
TEST_F(ApplicationCoreTest, Given_PendingFutures_When_TheCoreIsDestroyedFirst_Then_ReleasingThemLaterIsHarmless)
{
    pendingStart();
    makeCore();
    startAndRun();

    m_core.reset();
    m_startPromise = as::Promise<void>{}; // breaks the future of a core that is gone
    as::testing::processEvents();

    EXPECT_TRUE(stops().empty());
}

// NOLINTEND(readability-function-cognitive-complexity)

} // namespace
