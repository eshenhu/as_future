// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/runtime.h"
#include "as/testing/test_executor.h"

#include <gtest/gtest.h>

#include <memory>

namespace as::testing {

/**
 * @brief The gtest fixture of the test runtime.
 *
 * SetUp() starts a runtime generation whose only executor is a fresh TestExecutor on the test thread, and TearDown()
 * ends it, so every test starts with a new executor, a new virtual clock at zero and an empty queue. A test drives the
 * executor with processEvents() and never sleeps.
 *
 * A derived fixture that overrides SetUp() or TearDown() calls these first and last.
 *
 * @code{.cpp}
 * TEST_F(as::testing::Test, PostedTaskRunsOnProcessEvents)
 * {
 *     bool ran = false;
 *     as::Executor::thisThread()->post([&ran] { ran = true; });
 *     as::testing::processEvents();
 *     EXPECT_TRUE(ran);
 * }
 * @endcode
 *
 * @see TestExecutor, TestExecutorFactory, processEvents()
 */
class Test : public ::testing::Test
{
protected:
    /**
     * @brief Start a runtime generation with a new TestExecutorFactory.
     *
     * The generation's executor is created on the calling thread, which is the test thread. Creating an executor on any
     * other thread aborts (AS-RT-009).
     */
    void SetUp() override
    {
        Runtime::initialize(std::make_unique<TestExecutorFactory>());
    }

    /**
     * @brief End the runtime generation.
     *
     * Terminating the runtime ends its generation, so the executor of this test is never handed out again. A test should
     * destroy its own contexts before the body returns, so that nothing is pending when the executor goes away.
     */
    void TearDown() override
    {
        Runtime::terminate();
    }
};

} // namespace as::testing
