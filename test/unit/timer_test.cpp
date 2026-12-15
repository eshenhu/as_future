// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/event_loop.h"
#include "timer_suite.h"

namespace {

struct EventLoopTypes
{
    using ExecutorType = as::EventLoop;
    using FactoryType = as::EventLoopFactory;
};

} // namespace

AS_INSTANTIATE_TIMER_SUITE(EventLoop, EventLoopTypes);
