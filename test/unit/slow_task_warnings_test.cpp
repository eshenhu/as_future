// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/event_loop.h"
#include "slow_task_warnings.h"

namespace {

struct EventLoopTypes
{
    using ExecutorType = as::EventLoop;
    using FactoryType = as::EventLoopFactory;
};

} // namespace

AS_INSTANTIATE_SLOW_TASK_WARNINGS(EventLoop, EventLoopTypes);
