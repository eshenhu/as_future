// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// One snippet per macro, so that each test compiles exactly one forbidden copy or move.
#include "as/context.h"
#include "as/function.h"
#include "as/thread.h"
#include "as/timer.h"

#include <memory>
#include <utility>

namespace {

[[maybe_unused]] void use([[maybe_unused]] as::MoveOnlyFunction<void()>& function, [[maybe_unused]] as::Context& context,
                          [[maybe_unused]] as::Timer& timer, [[maybe_unused]] as::Thread& thread)
{
#if defined(FUNCTION_COPY_CONSTRUCT)
    // AS-MF-009: copy construction does not compile.
    as::MoveOnlyFunction<void()> copy{function};
#elif defined(FUNCTION_COPY_ASSIGN)
    // AS-MF-009: copy assignment does not compile.
    as::MoveOnlyFunction<void()> other;
    other = function;
#elif defined(CONTEXT_COPY_CONSTRUCT)
    // AS-CX-002: a Context is not copyable.
    as::Context copy{context};
#elif defined(CONTEXT_MOVE_CONSTRUCT)
    // AS-CX-002: a Context is not movable.
    as::Context moved{std::move(context)};
#elif defined(CONTEXT_COPY_ASSIGN)
    // AS-CX-002: a Context cannot be copy-assigned.
    as::Context other;
    other = context;
#elif defined(CONTEXT_MOVE_ASSIGN)
    // AS-CX-002: a Context cannot be move-assigned.
    as::Context other;
    other = std::move(context);
#elif defined(TIMER_COPY_CONSTRUCT)
    // AS-TM-002: a Timer is not copyable.
    as::Timer copy{timer};
#elif defined(TIMER_MOVE_CONSTRUCT)
    // AS-TM-002: a Timer is not movable.
    as::Timer moved{std::move(timer)};
#elif defined(TIMER_COPY_ASSIGN)
    // AS-TM-002: a Timer cannot be copy-assigned.
    as::Timer& other = timer;
    timer = other;
#elif defined(TIMER_MOVE_ASSIGN)
    // AS-TM-002: a Timer cannot be move-assigned.
    timer = std::move(timer);
#elif defined(THREAD_COPY_CONSTRUCT)
    // AS-TH-011: a Thread is not copyable.
    as::Thread copy{thread};
#elif defined(THREAD_COPY_ASSIGN)
    // AS-TH-011: a Thread cannot be copy-assigned.
    as::Thread& other = thread;
    thread = other;
#else
#error "Define one of the snippet macros, see BUILD.bazel"
#endif
}

} // namespace
