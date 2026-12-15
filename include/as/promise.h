// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"
#include "as/detail/shared_state.h"
#include "as/future.h"

#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

namespace as {

/**
 * @brief The producer-side handle through which a single result is delivered exactly once.
 *
 * When a promise is fulfilled, a future becomes ready. A Promise is a copyable handle: all copies refer to one shared
 * state, so it can be captured by value into the work that fulfills it.
 *
 * - A promise is fulfilled at most once, through any copy; a second call is a contract violation.
 * - future() at most once, through any copy; a second call is a contract violation.
 * - When the last copy dies unfulfilled, the future is broken, and a broken future never runs its continuation. The
 *   continuation is released. Users never see an error value.
 *
 * Using a moved-from Promise for anything but assignment or destruction is a contract violation.
 *
 * @par Thread-safety
 * Any thread can fulfill a promise, as long as no contract is violated.
 *
 * @code{.cpp}
 * as::Future<int> fibonacci(as::Thread& thread, int i)
 * {
 *     as::Promise<int> promise;
 *     thread.post([promise, i] { promise.fulfill(syncFibonacci(i)); });
 *     return promise.future();
 * }
 * @endcode
 *
 * @tparam T The result type, or @c void.
 * @see Future
 */
template<typename T>
class Promise
{
public:
    /**
     * @brief Create a promise with a new pending state.
     *
     * The state is created here and is pending until fulfill() is called on any copy of the promise. If every copy is
     * destroyed first, the state is broken (AS-BK-001).
     */
    Promise()
        : m_owner{std::make_shared<detail::PromiseOwner<T>>(std::make_shared<detail::SharedState<T>>())}
    {}

    Promise(const Promise&) = default;
    Promise& operator=(const Promise&) = default;
    Promise(Promise&&) noexcept = default;
    Promise& operator=(Promise&&) noexcept = default;
    ~Promise() = default;

    /**
     * @brief Fulfill the promise with @p value, which makes the future ready.
     *
     * This method stores @p value and makes the state ready. The continuation attached to the future, if any, runs on its
     * context's executor, never inline. Fulfilling a promise that is already fulfilled is a contract violation.
     *
     * @param value The result. Moved into the state, so a move-only type works.
     */
    template<typename U = T>
        requires(!std::is_void_v<U>)
    void fulfill(std::type_identity_t<U> value) const
    {
        owner().state()->fulfill(std::move(value));
    }

    /**
     * @brief Fulfill a @c Promise<void>, which makes the future ready.
     *
     * This method behaves as fulfill(value) does, with no value. Fulfilling it a second time is a contract violation.
     */
    void fulfill() const
        requires(std::is_void_v<T>)
    {
        owner().state()->fulfill(std::monostate{});
    }

    /**
     * @brief Fulfill the promise, so that a promise can be passed directly as a callback.
     *
     * This operator is the same as fulfill(value), so a promise can be given to any API that takes a callback.
     *
     * @param value The result.
     */
    template<typename U = T>
        requires(!std::is_void_v<U>)
    void operator()(std::type_identity_t<U> value) const
    {
        fulfill(std::move(value));
    }

    /**
     * @brief Fulfill a @c Promise<void>, so that it can be passed directly as a callback.
     *
     * This operator is the same as fulfill().
     */
    void operator()() const
        requires(std::is_void_v<T>)
    {
        fulfill();
    }

    /**
     * @brief Get the future of this promise.
     *
     * This method returns a future of the state. The future becomes ready when the promise is fulfilled, and is broken
     * when the last copy of the promise is destroyed unfulfilled. May be called once, through any copy of the promise.
     * A second call is a contract violation.
     *
     * @return The future.
     */
    [[nodiscard]] Future<T> future() const
    {
        auto state = owner().state();
        state->claimFuture();
        return Future<T>{std::move(state)};
    }

private:
    [[nodiscard]] const detail::PromiseOwner<T>& owner() const
    {
        assertThat(m_owner != nullptr, "Promise used after it was moved from");
        return *m_owner;
    }

    std::shared_ptr<detail::PromiseOwner<T>> m_owner;
};

} // namespace as
