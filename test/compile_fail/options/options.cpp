// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// One snippet per macro, so that each test compiles exactly one violation of the Options rules.
#include "as/app/options.h"

#include <string>
#include <vector>

namespace {

[[maybe_unused]] void use([[maybe_unused]] as::Options& options)
{
#if defined(ADD_FLOAT)
    // AS-OP-001: float is not an option type.
    options.add<float>("x", "help");
#elif defined(ADD_UNSIGNED)
    // AS-OP-001: unsigned is not an option type.
    options.add<unsigned>("x", "help");
#elif defined(ADD_VECTOR_OF_INT)
    // AS-OP-001: only std::vector<std::string> is a list type.
    options.add<std::vector<int>>("x", "help");
#elif defined(VALUE_FLOAT)
    // AS-OP-001: value<T> has the same type restriction.
    const auto result = options.value<float>("x");
    (void)result;
#elif defined(VALUE_FALLBACK_CONST_CHAR_PTR)
    // AS-OP-001: value<T>(name, fallback) has the same type restriction.
    const auto result = options.value<const char*>("x", "fallback");
    (void)result;
#endif
}

} // namespace
