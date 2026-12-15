// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/executor.h"
#include "as/function.h"

#include <atomic>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace as {

/**
 * @brief A dedicated OS thread that owns and runs its own executor.
 *
 * The constructor starts a thread, which creates its executor through the runtime factory (see
 * Executor::thisThread()) and runs it until the Thread is joined. Tasks posted to the Thread run on that thread, in the
 * order in which they were posted. A Context can bind to executor().
 *
 * The creator must end the thread with join() or syncJoin() before destroying the Thread; destroying a Thread that was
 * not joined is a contract violation. An exception that escapes the thread's executor (the default exception handler
 * re-throws) is logged and calls @c std::terminate().
 *
 * A Thread is not an Executor, and it is neither copyable nor movable. While any Thread exists, Runtime::terminate()
 * is a contract violation.
 *
 * @par Thread-safety
 * post() and executor() are thread-safe. All other members, and the destructor, must be called from the thread that
 * created the Thread; calling them from another thread is a contract violation.
 *
 * @code{.cpp}
 * as::Thread thread{"compute"};
 * thread.post([] { std::puts("on the thread"); });
 * thread.join([] { std::puts("joined, back on the creator's executor"); });
 * @endcode
 *
 * @see Executor, Runtime
 */
class Thread
{
public:
    /** @brief Invoked on the creator's executor once join() has joined the thread. */
    using JoinedCallback = MoveOnlyFunction<void()>;

    /**
     * @brief Start a thread with its own executor.
     *
     * This constructor returns only after the new thread has created its executor through the runtime factory, so
     * executor() is valid from then on. A @p name longer than 15 bytes is cut to 15. When a name is given, the new
     * thread sets it as its operating-system name; an unnamed Thread keeps the name the operating system gives it.
     *
     * @param name The name of the thread, or @c std::nullopt for none.
     */
    explicit Thread(std::optional<std::string_view> name = std::nullopt);

    /**
     * @brief Destroy a joined Thread.
     *
     * If join() was called and the thread has not ended yet, this destructor waits for it; @c onJoined still runs when
     * the creator's executor processes it. Destroying a Thread that was not joined, or destroying it from a thread other
     * than its creator, is a contract violation.
     */
    ~Thread();

    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    Thread(Thread&&) = delete;
    Thread& operator=(Thread&&) = delete;

    /**
     * @brief Post a task to the thread.
     *
     * This method enqueues @p task to be executed as soon as possible on the thread, as Executor::post(Task) does.
     * Posting after join() or syncJoin() was called is a contract violation; posting directly to a retained executor()
     * is not (the executor keeps such tasks and destroys them with itself).
     *
     * @param task The task to run.
     */
    void post(Executor::Task task) noexcept;

    /**
     * @brief Post a delayed task to the thread.
     *
     * This method enqueues @p task to be executed no earlier than `executor()->now() + delay` on the thread, as
     * Executor::post(Delay,Task) does. Posting after join() or syncJoin() was called is a contract violation.
     *
     * @param delay The minimum time to wait before the task runs.
     * @param task The task to run.
     */
    void post(Executor::Delay delay, Executor::Task task) noexcept;

    /**
     * @brief Get the executor of the thread.
     *
     * Inside the thread, Executor::thisThread() returns the same executor.
     *
     * @return The executor. Never null.
     */
    [[nodiscard]] const std::shared_ptr<Executor>& executor() const noexcept;

    /**
     * @brief Get the name of the thread.
     *
     * @return The name given to the constructor, cut to 15 bytes, or an empty string if none was given.
     */
    [[nodiscard]] std::string_view name() const noexcept;

    /**
     * @brief Join the thread asynchronously.
     *
     * This method returns at once. The thread first runs the immediate tasks that are already queued, then drops the
     * delayed tasks that are still pending (destroying them and their captures), stops its executor and ends. The
     * creator's executor (Executor::thisThread() of the calling thread) then joins the thread and invokes @p onJoined.
     *
     * Calling join() or syncJoin() a second time is a contract violation.
     *
     * @param onJoined Invoked on the creator's executor after the thread was joined. May be empty.
     */
    void join(JoinedCallback onJoined) noexcept;

    /**
     * @brief Join the thread, blocking until it has ended.
     *
     * This method does what join() does, and returns once the thread has ended.
     *
     * Calling join() or syncJoin() a second time is a contract violation.
     */
    void syncJoin() noexcept;

private:
    struct State;

    static void runWorker(const std::shared_ptr<State>& state, const std::string& name,
                          std::promise<std::shared_ptr<Executor>> ready) noexcept;

    void requestJoin() noexcept;
    void postFinish() noexcept;
    [[nodiscard]] bool isCreatorThread() const noexcept;

    std::string m_name;
    std::thread::id m_creator;
    std::shared_ptr<State> m_state;
    std::shared_ptr<Executor> m_executor;
    std::atomic<bool> m_joinRequested{false};
};

} // namespace as
