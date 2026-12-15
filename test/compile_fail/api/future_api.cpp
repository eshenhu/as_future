// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// One snippet per macro, so that each test compiles exactly one violation of the Future API.
#include "as/context.h"
#include "as/expected.h"
#include "as/future.h"
#include "as/promise.h"

#include <chrono>
#include <string>
#include <utility>

namespace {

[[maybe_unused]] void use([[maybe_unused]] const as::Context& context, [[maybe_unused]] as::Future<int> number,
                          [[maybe_unused]] as::Future<void> nothing, [[maybe_unused]] as::Future<as::Expected<int, as::Failure>> expected,
                          [[maybe_unused]] as::Future<std::string> text)
{
#if defined(THEN_TWO_ARGUMENTS)
    // AS-FP-010: a continuation of a Future<int> takes exactly one argument.
    std::ignore = number.then(context, [](int, int) {});
#elif defined(THEN_WRONG_ARGUMENT_TYPE)
    // AS-FP-010: the argument must accept the value type.
    std::ignore = text.then(context, [](int) {});
#elif defined(THEN_VOID_WITH_ARGUMENT)
    // AS-FP-010: a continuation of a Future<void> takes no argument.
    std::ignore = nothing.then(context, [](int) {});
#elif defined(THEN_NOT_CALLABLE)
    // AS-FP-010: the continuation must be callable.
    std::ignore = number.then(context, 42);
#elif defined(MAP_NOT_NOEXCEPT)
    // AS-FP-022: map() needs a noexcept callable.
    std::ignore = number.map([](int value) { return value; });
#elif defined(NO_GET)
    // AS-FP-023: there is no blocking get().
    std::ignore = number.get();
#elif defined(NO_WAIT)
    // AS-FP-023: there is no blocking wait().
    number.wait();
#elif defined(NO_WAIT_FOR)
    // AS-FP-023: there is no blocking waitFor().
    number.waitFor(std::chrono::milliseconds{1});
#elif defined(WHEN_OK_RETURNS_PLAIN_VALUE)
    // AS-WO-004: the continuation must return an Expected, not a plain value.
    std::ignore = expected.whenOk(context, [](int value) { return value; });
#elif defined(WHEN_OK_RETURNS_OTHER_ERROR)
    // AS-WO-004: the Expected returned has the same error type as the source.
    std::ignore = expected.whenOk(context, [](int value) { return as::Expected<int, std::string>{value}; });
#elif defined(WHEN_OK_ON_PLAIN_FUTURE)
    // AS-WO-007: whenOk() exists only for futures of Expected.
    std::ignore = number.whenOk(context, [](int value) { return as::Expected<int, as::Failure>{value}; });
#else
#error "Define one of the snippet macros, see BUILD.bazel"
#endif
}

} // namespace
