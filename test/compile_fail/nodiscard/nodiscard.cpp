// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// AS-FP-027: every function that creates a future is [[nodiscard]]; then(), map() and whenOk() are not. Compiled with
// -Werror=unused-result. One snippet per macro.
#include "as/composition.h"
#include "as/context.h"
#include "as/expected.h"
#include "as/future.h"
#include "as/promise.h"
#include "as/signal.h"

#include <chrono>
#include <utility>

namespace {

[[maybe_unused]] void use([[maybe_unused]] const as::Context& context, [[maybe_unused]] as::Promise<int>& promise,
                          [[maybe_unused]] const as::Signal<int>& signal, [[maybe_unused]] as::Future<int> number,
                          [[maybe_unused]] as::Future<int> other, [[maybe_unused]] as::Thread& thread,
                          [[maybe_unused]] as::Future<as::Expected<int, as::Failure>> expected)
{
#if defined(DROP_PROMISE_FUTURE)
    promise.future();
#elif defined(DROP_WHEN_ALL)
    as::whenAll(context, std::move(number));
#elif defined(DROP_WHEN_ANY)
    as::whenAny(context, std::move(number));
#elif defined(DROP_MAKE_TIMEOUT)
    as::makeTimeout(context, std::chrono::milliseconds{1});
#elif defined(DROP_EXPIRES_IN)
    as::expiresIn(context, std::chrono::milliseconds{1}, std::move(number));
#elif defined(DROP_EXECUTE_CONTEXT)
    as::execute(context, [] { return 1; });
#elif defined(DROP_EXECUTE_THREAD)
    as::execute(thread, [] { return 1; });
#elif defined(DROP_BIND)
    context.bind([] {});
#elif defined(DROP_BIND_DEFERRED)
    context.bindDeferred([] {});
#elif defined(DROP_SIGNAL_NEXT)
    signal.next();
#elif defined(KEEP_THEN)
    number.then(context, [](int) {});
#elif defined(KEEP_MAP)
    other.map([](int) noexcept {});
#elif defined(KEEP_WHEN_OK)
    expected.whenOk(context, [](int value) { return as::Expected<int, as::Failure>{value}; });
#else
#error "Define one of the snippet macros, see BUILD.bazel"
#endif
}

} // namespace
