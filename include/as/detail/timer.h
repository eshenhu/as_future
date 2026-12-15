// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/function.h"

#include <chrono>
#include <memory>

namespace as {

class Timer;

namespace detail {

class TaskRunner;

/**
 * @brief Create the one timer implementation, bound to @p runner.
 *
 * Executors call this from makeTimer(). It queues nothing.
 *
 * @param runner The task runner of the executor the timer is bound to.
 * @param interval The interval passed by the caller, before a negative value is turned into zero.
 * @param task The timer task.
 * @return The timer's only owner.
 */
[[nodiscard]] std::unique_ptr<Timer> createTimer(TaskRunner& runner, std::chrono::milliseconds interval, MoveOnlyFunction<bool()> task);

} // namespace detail

} // namespace as
