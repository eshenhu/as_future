// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/timer.h"

#include "as/assert.h"
#include "as/detail/task_runner.h"
#include "as/detail/timer.h"
#include "as/log/log.h"

#include <cstdint>
#include <optional>
#include <thread>
#include <utility>

namespace as {

namespace {

/// The interval to store. A negative value becomes zero and is logged at Warn under the library log context.
Timer::Interval acceptedInterval(Timer::Interval interval)
{
    if (interval < Timer::Interval::zero()) {
        log::warn(log::libraryContext(), "Negative timer interval of {} ms was truncated to zero", interval.count());
        return Timer::Interval::zero();
    }
    return interval;
}

/// Raises a flag for the lifetime of the object, including when the guarded call throws.
class ScopedFlag
{
public:
    explicit ScopedFlag(bool& flag) noexcept
        : m_flag{flag}
    {
        m_flag = true;
    }

    ~ScopedFlag() noexcept
    {
        m_flag = false;
    }

    ScopedFlag(const ScopedFlag&) = delete;
    ScopedFlag& operator=(const ScopedFlag&) = delete;
    ScopedFlag(ScopedFlag&&) = delete;
    ScopedFlag& operator=(ScopedFlag&&) = delete;

private:
    bool& m_flag;
};

} // namespace

/// The queued arm. Destroying it tells the timer, which ignores the notice when a newer arm is already posted.
struct Timer::ArmTask
{
    Timer* timer = nullptr;
    // m_ prefix so the constructor parameter can be named armId under GCC -Wshadow.
    std::uint64_t m_armId = 0;

    ArmTask(Timer* owner, std::uint64_t armId) noexcept
        : timer{owner}
        , m_armId{armId}
    {}

    ArmTask(const ArmTask&) = delete;
    ArmTask& operator=(const ArmTask&) = delete;

    ArmTask(ArmTask&& other) noexcept
        : timer{std::exchange(other.timer, nullptr)}
        , m_armId{other.m_armId}
    {}

    ArmTask& operator=(ArmTask&& other) noexcept
    {
        if (this != &other) {
            notifyDropped();
            timer = std::exchange(other.timer, nullptr);
            m_armId = other.m_armId;
        }
        return *this;
    }

    ~ArmTask()
    {
        notifyDropped();
    }

    void operator()() const
    {
        timer->fired();
    }

    void notifyDropped() noexcept
    {
        if (timer == nullptr) {
            return;
        }
        Timer* const owner = std::exchange(timer, nullptr);
        owner->armDiscarded(m_armId);
    }
};

struct Timer::State
{
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): the executor's runner outlives every timer on it.
    detail::TaskRunner& runner;
    Interval interval;
    Task task;
    bool running = false;
    bool hasArm = false;
    // True only while fired() is inside the task, so start() does not arm at now().
    bool inTask = false;
    // The task's calls to start() and stop() end on start(). One arm is posted after it returns.
    bool endsOnStart = false;
    std::uint64_t sequence = 0;
    // Bumps on every arm(). A discarded arm clears the timer only when it is still this arm.
    std::uint64_t armId = 0;
    // Set by setTask while the current task is still executing. Installed after that call returns.
    std::optional<Task> replacement;
    // Due time of the armed run. The next repeat is measured from it, not from when the task returns.
    Interval due{};
    // The thread that called construct() or makeTimer(). createTimer runs on that thread.
    std::thread::id creator;

    // Parameter names differ from the members so GCC -Wshadow accepts the constructor.
    State(detail::TaskRunner& taskRunner, Interval initialInterval, Task initialTask)
        : runner{taskRunner}
        , interval{initialInterval}
        , task{std::move(initialTask)}
        , creator{std::this_thread::get_id()}
    {}
};

Timer::Timer(Key /*key*/, std::unique_ptr<State> state)
    : m_state{std::move(state)}
{}

std::unique_ptr<Timer> Timer::adopt(std::unique_ptr<State> state)
{
    return std::make_unique<Timer>(Key{}, std::move(state));
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
Timer::~Timer()
{
    assertThat(isCreatorThread(), "Timer destroyed from a thread other than the one that created it");
    assertThat(!m_state->inTask, "Timer destroyed from inside its task");
    dropArm();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
Timer::Interval Timer::interval() const noexcept
{
    assertThat(isCreatorThread(), "Timer::interval() called from a thread other than the one that created it");
    return m_state->interval;
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Timer::setInterval(Interval interval) noexcept
{
    assertThat(isCreatorThread(), "Timer::setInterval() called from a thread other than the one that created it");
    if (!check(!m_state->running, "Timer::setInterval() called on a running timer")) {
        return;
    }
    m_state->interval = acceptedInterval(interval);
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Timer::setTask(Task task) noexcept
{
    assertThat(isCreatorThread(), "Timer::setTask() called from a thread other than the one that created it");
    if (!check(!m_state->running, "Timer::setTask() called on a running timer")) {
        return;
    }
    // This call is still inside the task. Replacing the slot here would destroy the call that is on the stack.
    if (m_state->inTask) {
        m_state->replacement = std::move(task);
        return;
    }
    m_state->task = std::move(task);
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
bool Timer::isRunning() const noexcept
{
    assertThat(isCreatorThread(), "Timer::isRunning() called from a thread other than the one that created it");
    return m_state->running;
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Timer::start() noexcept
{
    assertThat(isCreatorThread(), "Timer::start() called from a thread other than the one that created it");
    if (m_state->inTask) {
        m_state->running = true;
        m_state->endsOnStart = true;
        return;
    }
    dropArm();
    m_state->running = true;
    arm(m_state->runner.now());
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Timer::stop() noexcept
{
    assertThat(isCreatorThread(), "Timer::stop() called from a thread other than the one that created it");
    if (!m_state->running) {
        return;
    }
    m_state->running = false;
    if (m_state->inTask) {
        m_state->endsOnStart = false;
        return;
    }
    dropArm();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
Timer::Interval Timer::remainingTime() const noexcept
{
    assertThat(isCreatorThread(), "Timer::remainingTime() called from a thread other than the one that created it");
    const auto now = m_state->runner.now();
    if (!m_state->running || !m_state->hasArm || m_state->due <= now) {
        return Interval::zero();
    }
    return m_state->due - now;
}

bool Timer::isCreatorThread() const noexcept
{
    return std::this_thread::get_id() == m_state->creator;
}

void Timer::fired()
{
    const auto firedDue = m_state->due;
    m_state->hasArm = false;
    m_state->endsOnStart = false;
    [[maybe_unused]] const ScopedFlag inTask{m_state->inTask};
    // setTask during the call parks the replacement. The executing task stays alive until that call returns.
    const auto installReplacement = [this]() noexcept {
        if (!m_state->replacement.has_value()) {
            return;
        }
        m_state->task = std::move(*m_state->replacement);
        m_state->replacement.reset();
    };
    bool repeat = false;
    try {
        repeat = m_state->task();
    } catch (...) {
        // A throw does not reschedule, including when the task called start() before throwing.
        m_state->running = false;
        m_state->endsOnStart = false;
        installReplacement();
        throw;
    }
    installReplacement();
    // The last in-task start() arms once after the task returns. The last in-task stop() arms nothing.
    if (m_state->endsOnStart || (repeat && m_state->running)) {
        arm(firedDue);
        return;
    }
    m_state->running = false;
}

void Timer::arm(std::chrono::milliseconds base) noexcept
{
    static_assert(sizeof(ArmTask) <= 3 * sizeof(void*), "the queued arm stays inline in the task queue");
    m_state->due = detail::dueTime(base, m_state->interval);
    const std::uint64_t armId = ++m_state->armId;
    m_state->sequence = m_state->runner.post(base, m_state->interval, ArmTask{this, armId});
    m_state->hasArm = true;
}

void Timer::armDiscarded(std::uint64_t armId) noexcept
{
    // stop() and ~Timer() clear hasArm before they drop, so this is the queue discarding an arm on its own.
    // The arm fired() already replaced has a newer id and must keep running.
    if (!m_state->hasArm || m_state->armId != armId) {
        return;
    }
    m_state->hasArm = false;
    m_state->running = false;
}

void Timer::dropArm() noexcept
{
    if (!m_state->hasArm) {
        return;
    }
    m_state->hasArm = false;
    m_state->runner.drop(m_state->sequence);
}

namespace detail {

std::unique_ptr<Timer> createTimer(TaskRunner& runner, Timer::Interval interval, Timer::Task task)
{
    return Timer::adopt(std::make_unique<Timer::State>(runner, acceptedInterval(interval), std::move(task)));
}

} // namespace detail

} // namespace as
