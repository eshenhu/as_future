// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/detail/task_queue.h"

#include <algorithm>
#include <utility>

namespace as::detail {

bool TaskQueue::runsAfter(const Entry& lhs, const Entry& rhs) noexcept
{
    if (lhs.due != rhs.due) {
        return lhs.due > rhs.due;
    }
    return lhs.sequence > rhs.sequence;
}

std::uint64_t TaskQueue::push(std::chrono::milliseconds due, Task task)
{
    const std::scoped_lock lock{m_mutex};
    const std::uint64_t sequence = m_nextSequence++;
    m_heap.push_back(Entry{.due = due, .sequence = sequence, .task = std::move(task)});
    std::ranges::push_heap(m_heap, runsAfter);
    return sequence;
}

void TaskQueue::drop(std::uint64_t sequence) noexcept
{
    Task dropped;
    {
        const std::scoped_lock lock{m_mutex};
        const auto it = std::ranges::find_if(m_heap, [sequence](const Entry& entry) { return entry.sequence == sequence; });
        if (it == m_heap.end()) {
            return;
        }
        dropped = std::move(it->task);
        m_heap.erase(it);
        std::ranges::make_heap(m_heap, runsAfter);
    }
}

std::optional<TaskQueue::DueTask> TaskQueue::popDue(std::chrono::milliseconds now, std::uint64_t pushedBefore)
{
    const std::scoped_lock lock{m_mutex};
    if (m_heap.empty() || m_heap.front().due > now) {
        return std::nullopt;
    }
    // The front is the earliest due task. When this call may run it, that is the one to take.
    if (m_heap.front().sequence < pushedBefore) {
        std::ranges::pop_heap(m_heap, runsAfter);
        DueTask dueTask{.due = m_heap.back().due, .task = std::move(m_heap.back().task)};
        m_heap.pop_back();
        return dueTask;
    }
    // A newer task can be due sooner than one this call is allowed to run. Leave it queued and take the older one.
    auto best = m_heap.end();
    for (auto it = m_heap.begin(); it != m_heap.end(); ++it) {
        if (it->due > now || it->sequence >= pushedBefore) {
            continue;
        }
        if (best == m_heap.end() || runsAfter(*best, *it)) {
            best = it;
        }
    }
    if (best == m_heap.end()) {
        return std::nullopt;
    }
    DueTask dueTask{.due = best->due, .task = std::move(best->task)};
    m_heap.erase(best);
    std::ranges::make_heap(m_heap, runsAfter);
    return dueTask;
}

void TaskQueue::discardAll()
{
    std::vector<Entry> discarded;
    {
        const std::scoped_lock lock{m_mutex};
        discarded.swap(m_heap);
    }
}

std::optional<std::chrono::milliseconds> TaskQueue::nextDueTime() const
{
    const std::scoped_lock lock{m_mutex};
    if (m_heap.empty()) {
        return std::nullopt;
    }
    return m_heap.front().due;
}

std::uint64_t TaskQueue::pushedCount() const
{
    const std::scoped_lock lock{m_mutex};
    return m_nextSequence;
}

} // namespace as::detail
