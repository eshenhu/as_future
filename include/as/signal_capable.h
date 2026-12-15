// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <functional>
#include <map>

namespace as {

/**
 * @brief The POSIX signals that an executor can turn into tasks.
 *
 * A POSIX signal is the operating-system mechanism, such as @c SIGINT or @c SIGTERM. It is not an @c as::Signal, which
 * is a many-shot notifier. Only the two POSIX signals that ask a program to end are supported (AS-PS-001). Every other
 * POSIX signal keeps its disposition.
 */
enum class PosixSignal
{
    Interrupt, ///< @c SIGINT, for example Ctrl-C.
    Terminate, ///< @c SIGTERM, for example @c kill or a service manager stopping the program.
};

/**
 * @brief Optional interface of an executor that runs a handler when a POSIX signal arrives.
 *
 * A POSIX signal is the operating-system mechanism, not an @c as::Signal. An executor that supports it derives from this
 * interface besides Executor, so the Executor contract does not change (AS-EX-021). Only AsioExecutor does; EventLoop
 * and TestExecutor do not. Code that holds an @c Executor asks for the capability with @c dynamic_cast<SignalCapable*>.
 *
 * @par Thread-safety
 * setSignalHandlers() may be called before run(), or from a task of the executor. Calling it from another thread while
 * the executor is running is a contract violation (AS-PS-005).
 *
 * @see AsioExecutor, PosixSignal
 */
class SignalCapable
{
public:
    /**
     * @brief The handler of one POSIX signal.
     *
     * It receives the POSIX signal that caused the call.
     */
    using Handler = std::function<void(PosixSignal)>;

    /**
     * @brief The handlers to install, by POSIX signal.
     *
     * The handler for each POSIX signal.
     */
    using Handlers = std::map<PosixSignal, Handler>;

    SignalCapable() = default;
    SignalCapable(const SignalCapable&) = delete;
    SignalCapable& operator=(const SignalCapable&) = delete;
    SignalCapable(SignalCapable&&) = delete;
    SignalCapable& operator=(SignalCapable&&) = delete;
    virtual ~SignalCapable() = default;

    /**
     * @brief Replace the POSIX-signal handlers of this executor.
     *
     * A handler runs as a task on the executor's thread, in the order the POSIX signals arrived, and never inside the
     * POSIX signal itself (AS-PS-003). A POSIX signal that arrives while the executor is not running is delivered when
     * it runs again. All handlers set before are replaced by @p handlers. An empty map removes them and restores the
     * disposition that the process had before the first call. A POSIX signal that has no handler keeps its default
     * disposition (AS-PS-004, AS-PS-006).
     *
     * This method may be called before run(), or from a task of the executor. Calling it from another thread while the
     * executor is running is a contract violation (AS-PS-005).
     *
     * @param handlers The handler for each POSIX signal. A handler that is empty is a contract violation.
     */
    virtual void setSignalHandlers(Handlers handlers) = 0;
};

} // namespace as
