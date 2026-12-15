// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// One snippet per macro, so that each test compiles exactly one violation of the Signal rules.
#include "as/signal.h"

#include "as/context.h"
#include "as/subscription.h"

#include <string>
#include <utility>

namespace {

[[maybe_unused]] void use([[maybe_unused]] as::Signal<int>& signal, [[maybe_unused]] const as::Context& context)
{
#if defined(SIGNAL_COPY_CONSTRUCT)
    // AS-SG-002: a Signal is not copyable.
    as::Signal<int> copy{signal};
#elif defined(SIGNAL_MOVE_CONSTRUCT)
    // AS-SG-002: a Signal is not movable.
    as::Signal<int> moved{std::move(signal)};
#elif defined(SIGNAL_COPY_ASSIGN)
    // AS-SG-002: a Signal cannot be copy-assigned.
    as::Signal<int> other;
    other = signal;
#elif defined(SIGNAL_MOVE_ASSIGN)
    // AS-SG-002: a Signal cannot be move-assigned.
    as::Signal<int> other;
    other = std::move(signal);
#elif defined(SUBSCRIBE_WRONG_ARGUMENT_TYPE)
    // AS-SG-006: the subscriber must accept the signal's arguments.
    const as::Subscription subscription = signal.subscribe([](const std::string&) {});
#elif defined(SUBSCRIBE_TOO_MANY_PARAMETERS)
    // AS-SG-006: the subscriber must accept the signal's arguments.
    const as::Subscription subscription = signal.subscribe([](int, int) {});
#elif defined(SUBSCRIBE_NOT_CALLABLE)
    // AS-SG-006: the subscriber must be callable.
    const as::Subscription subscription = signal.subscribe(42);
#elif defined(SUBSCRIBE_DROPPED_RESULT)
    // AS-SG-006: ignoring the Subscription ends it at once, so the result is [[nodiscard]]. Compiled with
    // -Werror=unused-result.
    signal.subscribe([](int) {});
#elif defined(CONTEXT_SUBSCRIBE_WRONG_ARGUMENT_TYPE)
    // AS-SG-007: the contextual subscriber must accept the signal's arguments.
    signal.subscribe(context, [](const std::string&) {});
#elif defined(CONTEXT_SUBSCRIBE_TOO_MANY_PARAMETERS)
    // AS-SG-007: the contextual subscriber must accept the signal's arguments.
    signal.subscribe(context, [](int, int) {});
#elif defined(CONTEXT_SUBSCRIBE_NOT_CALLABLE)
    // AS-SG-007: the contextual subscriber must be callable.
    signal.subscribe(context, 42);
#else
#error "Define one of the snippet macros, see BUILD.bazel"
#endif
}

} // namespace
