// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/thread.h"

#include "as/assert.h"
#include "as/detail/live_threads.h"
#include "as/detail/thread_name.h"
#include "as/log/log.h"

#include <cstddef>
#include <exception>
#include <tuple>
#include <utility>

namespace as {

namespace {

constexpr std::size_t maxNameLength = 15;

[[nodiscard]] std::string cutName(std::optional<std::string_view> name)
{
    return name ? std::string{name->substr(0, maxNameLength)} : std::string{};
}

} // namespace

/// Shared by the Thread, its worker and the task that completes an asynchronous join.
struct Thread::State
{
    std::thread thread;               ///< Only touched on the creator's thread.
    std::shared_ptr<Executor> joiner; ///< Set by join() before the finish task is posted; read by the worker after it ran.
    JoinedCallback onJoined;          ///< Only touched on the creator's thread.
    bool finished = false;            ///< Only touched on the worker.
};

Thread::Thread(std::optional<std::string_view> name)
    : m_name{cutName(name)}
    , m_creator{std::this_thread::get_id()}
    , m_state{std::make_shared<State>()}
{
    detail::threadConstructed();
    std::promise<std::shared_ptr<Executor>> ready;
    std::future<std::shared_ptr<Executor>> executor = ready.get_future();
    m_state->thread = std::thread{runWorker, m_state, m_name, std::move(ready)};
    m_executor = executor.get();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
Thread::~Thread()
{
    assertThat(isCreatorThread(), "Thread destroyed on a thread other than the one that created it");
    assertThat(m_joinRequested.load(), "Thread destroyed without join() or syncJoin()");
    if (m_state->thread.joinable()) {
        m_state->thread.join();
    }
    detail::threadDestroyed();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Thread::post(Executor::Task task) noexcept
{
    assertThat(!m_joinRequested.load(), "Thread::post() called after join() or syncJoin()");
    m_executor->post(std::move(task));
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Thread::post(Executor::Delay delay, Executor::Task task) noexcept
{
    assertThat(!m_joinRequested.load(), "Thread::post() called after join() or syncJoin()");
    m_executor->post(delay, std::move(task));
}

const std::shared_ptr<Executor>& Thread::executor() const noexcept
{
    return m_executor;
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
std::string_view Thread::name() const noexcept
{
    assertThat(isCreatorThread(), "Thread::name() called from a thread other than the one that created the Thread");
    return m_name;
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Thread::join(JoinedCallback onJoined) noexcept
{
    assertThat(isCreatorThread(), "Thread::join() called from a thread other than the one that created the Thread");
    requestJoin();
    m_state->joiner = Executor::thisThread();
    m_state->onJoined = std::move(onJoined);
    postFinish();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Thread::syncJoin() noexcept
{
    assertThat(isCreatorThread(), "Thread::syncJoin() called from a thread other than the one that created the Thread");
    requestJoin();
    postFinish();
    m_state->thread.join();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Thread::runWorker(const std::shared_ptr<State>& state, const std::string& name, std::promise<std::shared_ptr<Executor>> ready) noexcept
{
    if (!name.empty()) {
        detail::setThisThreadName(name);
    }
    // A copy, not a reference: a task that starts a new runtime generation replaces what thisThread() refers to.
    const std::shared_ptr<Executor> executor = Executor::thisThread(); // NOLINT(performance-unnecessary-copy-initialization)
    ready.set_value(executor);
    try {
        // A task may stop the executor itself; only the finish task posted by a join ends the thread.
        while (!state->finished) {
            std::ignore = executor->run();
        }
    } catch (...) {
        log::error(log::libraryContext(), "An exception escaped the executor of Thread '{}'", name);
        std::terminate();
    }
    executor->discardQueuedTasks();
    if (const std::shared_ptr<Executor> joiner = std::move(state->joiner)) {
        joiner->post([state] {
            if (state->thread.joinable()) {
                state->thread.join();
            }
            if (JoinedCallback onJoined = std::move(state->onJoined)) {
                onJoined();
            }
        });
    }
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Thread::requestJoin() noexcept
{
    assertThat(!m_joinRequested.exchange(true), "Thread::join() or syncJoin() called twice");
}

void Thread::postFinish() noexcept
{
    m_executor->post([state = m_state, executor = m_executor.get()] {
        state->finished = true;
        executor->stop();
    });
}

bool Thread::isCreatorThread() const noexcept
{
    return std::this_thread::get_id() == m_creator;
}

} // namespace as
