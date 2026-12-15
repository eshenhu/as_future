// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/adapters/asio_executor.h"
#include "as/event_loop.h"
#include "as/signal_capable.h"
#include "as/testing/test_executor.h"

#include <gtest/gtest.h>

#include <csignal>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

namespace {

// AS-PS-002: only AsioExecutor supports the optional interface, so the Executor contract is unchanged (AS-EX-021).
static_assert(std::is_base_of_v<as::SignalCapable, as::AsioExecutor>);
static_assert(!std::is_base_of_v<as::SignalCapable, as::EventLoop>);
static_assert(!std::is_base_of_v<as::SignalCapable, as::testing::TestExecutor>);

// The test handlers only record that they ran: a signal handler for the "previous disposition" checks.
volatile std::sig_atomic_t previousHandlerCalls = 0;

extern "C" void previousHandler(int /*signal*/)
{
    previousHandlerCalls = previousHandlerCalls + 1;
}

// Installs previousHandler for a signal for the lifetime of the object, so a test can see what the executor restores.
class PreviousDisposition
{
public:
    explicit PreviousDisposition(int signal)
        : m_signal{signal}
    {
        previousHandlerCalls = 0;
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

    [[nodiscard]] bool isInstalled() const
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

// AS-PS-001, AS-PS-003: a real SIGTERM reaches the handler as a task on the executor thread, not inside raise().
TEST(PosixSignalTest, Given_TerminateHandler_When_SigtermRaised_Then_HandlerRunsAsATaskOnTheExecutorThread)
{
    as::AsioExecutor executor;
    std::vector<as::PosixSignal> received;
    bool onExecutorThread = false;
    bool running = false;
    executor.setSignalHandlers({
        {
            as::PosixSignal::Terminate,
            [&](as::PosixSignal signal) {
                received.push_back(signal);
                onExecutorThread = executor.isThisThread();
                running = executor.isRunning();
                executor.stop(7);
            },
        },
    });

    ASSERT_EQ(std::raise(SIGTERM), 0);
    EXPECT_TRUE(received.empty()); // not in the signal context: nothing ran yet
    const int exitCode = executor.run();

    EXPECT_EQ(exitCode, 7);
    EXPECT_EQ(received, std::vector{as::PosixSignal::Terminate});
    EXPECT_TRUE(onExecutorThread);
    EXPECT_TRUE(running);
}

// AS-PS-001
TEST(PosixSignalTest, Given_InterruptHandler_When_SigintRaised_Then_HandlerReceivesInterrupt)
{
    as::AsioExecutor executor;
    std::vector<as::PosixSignal> received;
    executor.setSignalHandlers({
        {
            as::PosixSignal::Interrupt,
            [&](as::PosixSignal signal) {
                received.push_back(signal);
                executor.stop();
            },
        },
    });

    ASSERT_EQ(std::raise(SIGINT), 0);
    std::ignore = executor.run();

    EXPECT_EQ(received, std::vector{as::PosixSignal::Interrupt});
}

// AS-PS-003: a signal that arrives while the executor is not running is delivered when it runs again; handlers run in
// the order the signals arrived.
TEST(PosixSignalTest, Given_TwoSignalsRaisedBeforeRun_When_Run_Then_HandlersRunInArrivalOrder)
{
    as::AsioExecutor executor;
    std::vector<as::PosixSignal> received;
    const auto record = [&](as::PosixSignal signal) {
        received.push_back(signal);
        if (received.size() == 2) {
            executor.stop();
        }
    };
    executor.setSignalHandlers({{as::PosixSignal::Interrupt, record}, {as::PosixSignal::Terminate, record}});

    ASSERT_EQ(std::raise(SIGTERM), 0);
    ASSERT_EQ(std::raise(SIGINT), 0);
    std::ignore = executor.run();

    EXPECT_EQ(received, (std::vector{as::PosixSignal::Terminate, as::PosixSignal::Interrupt}));
}

// AS-PS-003: the same holds for poll(), which needs no thread and no timing.
TEST(PosixSignalTest, Given_HandlerAndRaisedSignal_When_PolledUntilIdle_Then_HandlerRanOnce)
{
    as::AsioExecutor executor;
    int calls = 0;
    executor.setSignalHandlers({{as::PosixSignal::Terminate, [&](as::PosixSignal) { ++calls; }}});

    ASSERT_EQ(std::raise(SIGTERM), 0);
    while (executor.poll()) {
    }

    EXPECT_EQ(calls, 1);
}

// AS-PS-003: a handler stays installed, so a second signal calls it again.
TEST(PosixSignalTest, Given_Handler_When_SignalRaisedTwice_Then_HandlerRunsTwice)
{
    as::AsioExecutor executor;
    int calls = 0;
    executor.setSignalHandlers({
        {
            as::PosixSignal::Terminate,
            [&](as::PosixSignal) {
                if (++calls == 2) {
                    executor.stop();
                }
            },
        },
    });

    ASSERT_EQ(std::raise(SIGTERM), 0);
    while (executor.poll()) {
    }
    ASSERT_EQ(calls, 1);
    ASSERT_EQ(std::raise(SIGTERM), 0);
    std::ignore = executor.run();

    EXPECT_EQ(calls, 2);
}

// AS-PS-004: an empty map removes the handlers and restores the disposition from before the first call.
TEST(PosixSignalTest, Given_InstalledHandler_When_SetWithEmptyMap_Then_PreviousDispositionIsRestored)
{
    const PreviousDisposition previous{SIGTERM};
    as::AsioExecutor executor;
    executor.setSignalHandlers({{as::PosixSignal::Terminate, [](as::PosixSignal) {}}});
    EXPECT_FALSE(previous.isInstalled());

    executor.setSignalHandlers({});

    EXPECT_TRUE(previous.isInstalled());
    ASSERT_EQ(std::raise(SIGTERM), 0);
    EXPECT_EQ(previousHandlerCalls, 1);
}

// AS-PS-004: the destructor restores the disposition too, so no handler outlives the executor.
TEST(PosixSignalTest, Given_InstalledHandler_When_ExecutorDestroyed_Then_PreviousDispositionIsRestored)
{
    const PreviousDisposition previous{SIGINT};
    {
        as::AsioExecutor executor;
        executor.setSignalHandlers({{as::PosixSignal::Interrupt, [](as::PosixSignal) {}}});
    }

    EXPECT_TRUE(previous.isInstalled());
}

// AS-PS-004: a second call replaces the first; a signal that the new map leaves out goes back to its disposition.
TEST(PosixSignalTest, Given_TerminateHandler_When_ReplacedByInterruptHandler_Then_OnlyInterruptIsHandled)
{
    const PreviousDisposition previousTerminate{SIGTERM};
    as::AsioExecutor executor;
    int terminateCalls = 0;
    int interruptCalls = 0;
    executor.setSignalHandlers({{as::PosixSignal::Terminate, [&](as::PosixSignal) { ++terminateCalls; }}});

    executor.setSignalHandlers({
        {
            as::PosixSignal::Interrupt,
            [&](as::PosixSignal) {
                ++interruptCalls;
                executor.stop();
            },
        },
    });

    EXPECT_TRUE(previousTerminate.isInstalled());
    ASSERT_EQ(std::raise(SIGINT), 0);
    std::ignore = executor.run();
    EXPECT_EQ(interruptCalls, 1);
    EXPECT_EQ(terminateCalls, 0);
}

// AS-PS-006: a signal without a handler keeps the disposition it had.
TEST(PosixSignalTest, Given_OnlyTerminateHandler_When_Installed_Then_InterruptDispositionIsUntouched)
{
    const PreviousDisposition previousInterrupt{SIGINT};
    as::AsioExecutor executor;

    executor.setSignalHandlers({{as::PosixSignal::Terminate, [](as::PosixSignal) {}}});

    EXPECT_TRUE(previousInterrupt.isInstalled());
}

// AS-PS-004: removing and installing again works (the wait that the removal cancelled does not swallow the new handler).
TEST(PosixSignalTest, Given_RemovedHandlers_When_InstalledAgain_Then_NewHandlerReceivesTheSignal)
{
    const PreviousDisposition previous{SIGTERM};
    as::AsioExecutor executor;
    executor.setSignalHandlers({{as::PosixSignal::Terminate, [](as::PosixSignal) {}}});
    while (executor.poll()) {
    }
    executor.setSignalHandlers({});
    int calls = 0;
    executor.setSignalHandlers({
        {
            as::PosixSignal::Terminate,
            [&](as::PosixSignal) {
                ++calls;
                executor.stop();
            },
        },
    });

    ASSERT_EQ(std::raise(SIGTERM), 0);
    std::ignore = executor.run();

    EXPECT_EQ(calls, 1);
}

// AS-PS-005: a task of the running executor may replace the handlers.
TEST(PosixSignalTest, Given_RunningExecutor_When_TaskSetsHandlers_Then_NewHandlerReceivesTheSignal)
{
    as::AsioExecutor executor;
    int calls = 0;
    executor.post([&] {
        executor.setSignalHandlers({
            {
                as::PosixSignal::Terminate,
                [&](as::PosixSignal) {
                    ++calls;
                    executor.stop();
                },
            },
        });
        ASSERT_EQ(std::raise(SIGTERM), 0);
    });

    std::ignore = executor.run();

    EXPECT_EQ(calls, 1);
}

// AS-PS-005
TEST(PosixSignalDeathTest, Given_RunningExecutor_When_OtherThreadSetsHandlers_Then_ItAborts)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            as::AsioExecutor executor;
            const std::jthread loop{[&executor] { std::ignore = executor.run(); }};
            while (!executor.isRunning()) {
                std::this_thread::yield();
            }
            executor.setSignalHandlers({});
        },
        "setSignalHandlers");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
