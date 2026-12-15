// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/context.h"
#include "as/future.h"
#include "as/testing/fixture.h"
#include "as/testing/return_future.h"
#include "as/testing/test_promise.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>
#include <tuple>

namespace {

class AsyncService
{
public:
    AsyncService() = default;
    AsyncService(const AsyncService&) = delete;
    AsyncService& operator=(const AsyncService&) = delete;
    AsyncService(AsyncService&&) = delete;
    AsyncService& operator=(AsyncService&&) = delete;
    virtual ~AsyncService() = default;
    virtual as::Future<int> fetch(int id) = 0;
    virtual as::Future<void> ping() = 0;
    virtual as::Future<std::string> lookup(const std::string& key, int retries) = 0;
};

class MockAsyncService : public AsyncService
{
public:
    MOCK_METHOD(as::Future<int>, fetch, (int id), (override));
    MOCK_METHOD(as::Future<void>, ping, (), (override));
    MOCK_METHOD((as::Future<std::string>), lookup, (const std::string& key, int retries), (override));
};

class ReturnFutureTest : public as::testing::Test
{};

// TEST_F declares classes named after the Given_When_Then test name.
// NOLINTBEGIN(readability-identifier-naming, readability-function-cognitive-complexity)

// AS-TS-007
TEST_F(ReturnFutureTest, Given_MockedFetch_When_Called_Then_ReturnsTheFutureOfThePromiseAndItIsRequested)
{
    const as::Context context;
    MockAsyncService service;
    const as::testing::TestPromise<int> promise;
    EXPECT_CALL(service, fetch(42)).WillOnce(as::testing::ReturnFuture(promise));
    EXPECT_FALSE(promise.isRequested());
    int seen = 0;

    std::ignore = service.fetch(42).then(context, [&seen](int value) { seen = value; });

    EXPECT_TRUE(promise.isRequested());
    promise.fulfill(7);
    std::ignore = as::testing::processEvents();
    EXPECT_EQ(seen, 7);
    EXPECT_TRUE(promise.isCompleted());
}

// AS-TS-007 / void
TEST_F(ReturnFutureTest, Given_MockedVoidMethod_When_Called_Then_ReturnsTheVoidFuture)
{
    const as::Context context;
    MockAsyncService service;
    const as::testing::TestPromise<void> promise;
    EXPECT_CALL(service, ping()).WillOnce(as::testing::ReturnFuture(promise));
    bool ran = false;

    std::ignore = service.ping().then(context, [&ran] { ran = true; });
    promise.fulfill();
    std::ignore = as::testing::processEvents();

    EXPECT_TRUE(ran);
}

// AS-TS-007 / arguments
TEST_F(ReturnFutureTest, Given_MockedMethodWithArguments_When_Called_Then_ArgumentsAreIgnoredByTheAction)
{
    const as::Context context;
    MockAsyncService service;
    const as::testing::TestPromise<std::string> promise;
    EXPECT_CALL(service, lookup("key", 3)).WillOnce(as::testing::ReturnFuture(promise));
    std::string seen;

    std::ignore = service.lookup("key", 3).then(context, [&seen](std::string value) { seen = std::move(value); });
    promise.fulfill("found");
    std::ignore = as::testing::processEvents();

    EXPECT_EQ(seen, "found");
}

// NOLINTEND(readability-identifier-naming, readability-function-cognitive-complexity)

} // namespace
