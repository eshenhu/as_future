// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/function.h"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace as::detail {

/**
 * @brief The task queue that every executor shares.
 *
 * This class orders tasks by (due time, post sequence), so tasks with the same due time come out in the order in which
 * they were pushed. Tasks are moved out under the lock and run or destroyed by the caller after the lock is released,
 * so a task's destructor may push again.
 *
 * @par Thread-safety
 * All members are thread-safe.
 */
class TaskQueue
{
public:
    using Task = MoveOnlyFunction<void()>;

    /**
     * @brief Queue a task.
     *
     * @param due The executor time from which the task may run.
     * @param task The task.
     * @return The sequence number of the queued task. It identifies that one task to drop().
     */
    [[nodiscard]] std::uint64_t push(std::chrono::milliseconds due, Task task);

    /**
     * @brief Drop one queued task that has not started running, and destroy it outside the lock.
     *
     * Only a timer uses this, to drop its single pending arm. A task queued by post() is not dropped. If @p sequence
     * is not queued, this does nothing.
     *
     * @param sequence The value push() returned for the task.
     */
    void drop(std::uint64_t sequence) noexcept;

    /**
     * @brief A task taken from the queue, with the due time it was scheduled for.
     */
    struct DueTask
    {
        std::chrono::milliseconds due; ///< Executor time from which the task may run.
        Task task;                     ///< The task.
    };

    /**
     * @brief Take the earliest due task that was pushed before @p pushedBefore.
     *
     * A task pushed at a higher sequence can be due sooner than an older one. That newer task stays queued, so a call
     * that is not allowed to run it still runs the older task.
     *
     * @param now The current executor time.
     * @param pushedBefore Only tasks with a sequence number lower than this are taken; see pushedCount().
     * @return The earliest such task, or @c std::nullopt if there is none.
     */
    [[nodiscard]] std::optional<DueTask> popDue(std::chrono::milliseconds now, std::uint64_t pushedBefore);

    /**
     * @brief Destroy every queued task.
     *
     * The tasks are destroyed after the lock is released. A task pushed by one of their destructors stays queued.
     */
    void discardAll();

    /**
     * @brief Get the due time of the earliest task.
     *
     * @return The due time, or @c std::nullopt if the queue is empty.
     */
    [[nodiscard]] std::optional<std::chrono::milliseconds> nextDueTime() const;

    /**
     * @brief Get the number of tasks pushed so far, which is also the sequence number of the next one.
     *
     * @return The number of push() calls.
     */
    [[nodiscard]] std::uint64_t pushedCount() const;

private:
    struct Entry
    {
        std::chrono::milliseconds due;
        std::uint64_t sequence;
        Task task;
    };

    /// Heap order: the entry that runs first is at the front.
    static bool runsAfter(const Entry& lhs, const Entry& rhs) noexcept;

    mutable std::mutex m_mutex;
    std::vector<Entry> m_heap;
    std::uint64_t m_nextSequence = 0;
};

} // namespace as::detail
