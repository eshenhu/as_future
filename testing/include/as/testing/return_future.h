// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/future.h"
#include "as/testing/test_promise.h"

#include <gmock/gmock.h>

#include <utility>

namespace as::testing {

/**
 * @brief A gmock action that returns the future of a TestPromise.
 *
 * This function makes the one-line setup of a mocked method that returns a future. The action is a zero-argument callable, so
 * gmock ignores the arguments of the call, and it asks @p promise for its future, so the promise reports isRequested() once the mocked
 * method was called. The test fulfills the promise later. The action returns the future once: a second call of the mocked method through
 * the same promise is a contract violation (see TestPromise::future()).
 *
 * This header is in its own target, @c //testing:gmock, so that @c //testing stays gtest-only.
 *
 * @code{.cpp}
 * as::testing::TestPromise<int> promise;
 * EXPECT_CALL(mock, fetch(42)).WillOnce(as::testing::ReturnFuture(promise));
 *
 * auto future = mock.fetch(42);
 * EXPECT_TRUE(promise.isRequested());
 * promise.fulfill(7);
 * @endcode
 *
 * @tparam T The result type of the future, or @c void.
 * @param promise The promise whose future is returned. Copies share one promise.
 * @return A zero-argument callable that gmock accepts as an action in @c WillOnce().
 * @see TestPromise
 */
template<typename T>
[[nodiscard]] auto ReturnFuture(TestPromise<T> promise)
{
    return [promise = std::move(promise)]() -> Future<T> { return promise.future(); };
}

} // namespace as::testing
