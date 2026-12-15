// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"
#include "as/future.h"
#include "as/promise.h"

#include <memory>
#include <type_traits>
#include <utility>

namespace as::testing {

/**
 * @brief A promise for tests that fake an asynchronous interface.
 *
 * A test hands out the future of one promise (for example from a mocked method), fulfills it whenever it wants, and asks
 * whether the future was requested and whether the reply was delivered. A TestPromise is a copyable handle: all copies
 * share one promise and its flags. It is also callable, so it can be passed as a callback.
 *
 * - future() at most once, through any copy; a second call is a contract violation.
 * - fulfill() at most once, through any copy; a second call is a contract violation.
 *
 * @par Thread-safety
 * A TestPromise is for the test thread only. It is not thread-safe.
 *
 * @code{.cpp}
 * as::testing::TestPromise<int> reply;
 * EXPECT_CALL(service, fetch(42)).WillOnce(as::testing::ReturnFuture(reply));
 *
 * client.start(); // calls service.fetch(42) and attaches a continuation to the future
 * EXPECT_TRUE(reply.isRequested());
 *
 * reply.fulfill(7);
 * as::testing::processEvents(); // the continuation runs now
 * EXPECT_TRUE(reply.isCompleted());
 * @endcode
 *
 * @tparam T The result type, or @c void.
 * @see Promise
 */
template<typename T>
class TestPromise
{
public:
    /**
     * @brief Create a promise that was neither requested nor fulfilled.
     */
    TestPromise() = default;

    /**
     * @brief Get the future of the promise and record that it was requested.
     *
     * Requesting the future a second time, through this handle or any copy, is a contract violation.
     *
     * @return The future, which becomes ready after fulfill() and processing the events of its context.
     */
    [[nodiscard]] Future<T> future() const
    {
        assertThat(!m_shared->requested, "TestPromise::future() called twice");
        m_shared->requested = true;
        return m_shared->promise.future();
    }

    /**
     * @brief Fulfill the promise with @p value.
     *
     * Fulfilling a second time, through this handle or any copy, is a contract violation. A continuation attached to the
     * future runs when the events of its context are processed, never inline.
     *
     * @param value The result. Moved into the promise, so a move-only type works.
     */
    template<typename U = T>
        requires(!std::is_void_v<U>)
    void fulfill(std::type_identity_t<U> value) const
    {
        markFulfilled();
        m_shared->promise.fulfill(std::move(value));
    }

    /**
     * @brief Fulfill a @c TestPromise<void>.
     *
     * Behaves as fulfill(value) does, with no value.
     */
    void fulfill() const
        requires(std::is_void_v<T>)
    {
        markFulfilled();
        m_shared->promise.fulfill();
    }

    /**
     * @brief Fulfill the promise, so that it can be passed directly as a callback.
     *
     * Same as fulfill(value).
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
     * @brief Fulfill a @c TestPromise<void>, so that it can be passed directly as a callback.
     *
     * Same as fulfill().
     */
    void operator()() const
        requires(std::is_void_v<T>)
    {
        fulfill();
    }

    /**
     * @brief Tell whether future() was called.
     *
     * @return @c true after future() was called through any copy.
     */
    [[nodiscard]] bool isRequested() const noexcept
    {
        return m_shared->requested;
    }

    /**
     * @brief Tell whether the reply was delivered to a requested future.
     *
     * @return @c true only after both future() and fulfill() were called, in either order.
     */
    [[nodiscard]] bool isCompleted() const noexcept
    {
        return m_shared->requested && m_shared->fulfilled;
    }

private:
    struct Shared
    {
        Promise<T> promise;
        bool requested = false;
        bool fulfilled = false;
    };

    void markFulfilled() const
    {
        assertThat(!m_shared->fulfilled, "TestPromise fulfilled twice");
        m_shared->fulfilled = true;
    }

    std::shared_ptr<Shared> m_shared = std::make_shared<Shared>();
};

} // namespace as::testing
