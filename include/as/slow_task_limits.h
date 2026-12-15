// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <chrono>

namespace as {

/**
 * @brief Immutable thresholds for the slow-task warnings of an executor.
 *
 * An executor logs a warning under the @c ASFT log context when a task waits in the queue longer than
 * @ref maxWaitInQueueTime, or runs longer than @ref maxTaskExecutionTime. Both default to 2 seconds. A value of 0
 * disables that check. The limits are set when the executor or its factory is constructed; @ref Executor has no
 * setter for them.
 *
 * @par Thread-safety
 * This is an immutable value type: it is copyable and may be read from any thread after construction. Mutating a
 * local copy does not affect any executor that already received the limits.
 *
 * @see Executor, EventLoop, EventLoopFactory
 */
struct SlowTaskLimits
{
    /** @brief Maximum time a task may wait in the queue before a warning. 0 disables the check. */
    std::chrono::milliseconds maxWaitInQueueTime{std::chrono::seconds{2}};

    /** @brief Maximum time a task may run before a warning. 0 disables the check. */
    std::chrono::milliseconds maxTaskExecutionTime{std::chrono::seconds{2}};
};

} // namespace as
