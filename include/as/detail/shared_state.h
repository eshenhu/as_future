// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"
#include "as/function.h"

#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace as::detail {

/** @brief What a state stores for a result of type @p T: the value itself, or @c std::monostate for @c void. */
template<typename T>
using StoredValue = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

/**
 * @brief The one-shot state that a Promise fulfills and its Future reads (AS-FP-001).
 *
 * A state is pending until it is fulfilled, or broken when it can never become ready (AS-BK-001). It is thread-safe:
 * every member takes the mutex, and no user code runs under it (AS-FP-026; the continuations that Future::then() adds
 * are invoked after unlocking).
 *
 * @tparam T The result type, or @c void.
 */
template<typename T>
class SharedState
{
public:
    /** @brief The stored result type: @p T, or @c std::monostate for @c void. */
    using Value = StoredValue<T>;

    /** @brief What the state invokes with its result: the continuation installed by Future::then() or Future::map(). */
    using Continuation = MoveOnlyFunction<void(Value)>;

    /** @brief Create a pending state. */
    SharedState() = default;

    /**
     * @brief Create a state that is already ready.
     *
     * @param value The result.
     */
    explicit SharedState(Value value)
        : m_value{std::move(value)}
        , m_status{Status::Ready}
    {}

    SharedState(const SharedState&) = delete;
    SharedState& operator=(const SharedState&) = delete;
    SharedState(SharedState&&) = delete;
    SharedState& operator=(SharedState&&) = delete;
    ~SharedState() = default;

    /**
     * @brief Store the result and make the state ready.
     *
     * Fulfilling a state a second time is a contract violation (AS-FP-005).
     *
     * @param value The result.
     */
    void fulfill(Value value)
    {
        Continuation continuation;
        {
            const std::scoped_lock lock{m_mutex};
            assertThat(m_status == Status::Pending, "Promise fulfilled more than once");
            m_status = Status::Ready;
            if (!m_continuation) {
                m_value.emplace(std::move(value));
                return;
            }
            continuation = std::move(m_continuation);
        }
        continuation(std::move(value));
    }

    /**
     * @brief Mark a pending state broken. A ready state stays ready. Called when the last Promise handle dies.
     *
     * A continuation that was waiting for the result is destroyed here, after unlocking, and so are its captures.
     */
    void breakIfPending() noexcept
    {
        Continuation released;
        const std::scoped_lock lock{m_mutex};
        if (m_status == Status::Pending) {
            m_status = Status::Broken;
            released = std::move(m_continuation);
        }
        // `released` is declared before the lock, so it is destroyed after the lock is released.
    }

    /**
     * @brief Install the one continuation of the state (AS-FP-013).
     *
     * - Pending: the continuation is kept and invoked by fulfill(), on the fulfilling thread.
     * - Ready: the result is moved out and the continuation is invoked at once, on the calling thread.
     * - Broken: the continuation is destroyed without being invoked (AS-BK-007).
     *
     * The continuation never runs under the mutex. A second continuation is a contract violation.
     *
     * @param continuation Receives the result by value.
     */
    void attach(Continuation continuation)
    {
        std::optional<Value> ready;
        {
            const std::scoped_lock lock{m_mutex};
            assertThat(!m_continuationClaimed, "A future can have only one continuation (then() or map())");
            m_continuationClaimed = true;
            if (m_status == Status::Pending) {
                m_continuation = std::move(continuation);
                return;
            }
            if (m_status == Status::Ready) {
                ready = std::move(m_value);
                m_value.reset();
            }
        }
        if (ready) {
            continuation(std::move(*ready));
        }
    }

    /** @brief Record that the future was handed out. A second call is a contract violation (AS-FP-006). */
    void claimFuture()
    {
        const std::scoped_lock lock{m_mutex};
        assertThat(!m_futureClaimed, "Promise::future() called more than once");
        m_futureClaimed = true;
    }

    /** @brief Whether the state holds a result. */
    [[nodiscard]] bool isReady() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_status == Status::Ready;
    }

    /** @brief Whether the state can never become ready. */
    [[nodiscard]] bool isBroken() const
    {
        const std::scoped_lock lock{m_mutex};
        return m_status == Status::Broken;
    }

    /**
     * @brief Read the result of a ready state.
     *
     * Not part of the public API: it only exists so that the library and its tests can look at a result. Calling it on a
     * state that is not ready is a contract violation.
     *
     * @return The result.
     */
    [[nodiscard]] Value& value()
    {
        const std::scoped_lock lock{m_mutex};
        assertThat(m_status == Status::Ready && m_value.has_value(), "SharedState::value() called without a stored result");
        return *m_value;
    }

private:
    enum class Status
    {
        Pending,
        Ready,
        Broken
    };

    mutable std::mutex m_mutex;
    std::optional<Value> m_value;
    Status m_status = Status::Pending;
    Continuation m_continuation;
    bool m_continuationClaimed = false;
    bool m_futureClaimed = false;
};

/**
 * @brief Breaks the state when the last Promise handle goes away.
 *
 * All copies of a Promise share one owner, so the state is broken exactly when the last copy is destroyed while the
 * state is still pending, no matter how many Futures still refer to it.
 */
template<typename T>
class PromiseOwner
{
public:
    /** @brief Take over @p state. */
    explicit PromiseOwner(std::shared_ptr<SharedState<T>> state) noexcept
        : m_state{std::move(state)}
    {}

    PromiseOwner(const PromiseOwner&) = delete;
    PromiseOwner& operator=(const PromiseOwner&) = delete;
    PromiseOwner(PromiseOwner&&) = delete;
    PromiseOwner& operator=(PromiseOwner&&) = delete;

    ~PromiseOwner()
    {
        m_state->breakIfPending();
    }

    /** @brief The state the owner guards. */
    [[nodiscard]] const std::shared_ptr<SharedState<T>>& state() const noexcept
    {
        return m_state;
    }

private:
    std::shared_ptr<SharedState<T>> m_state;
};

} // namespace as::detail
