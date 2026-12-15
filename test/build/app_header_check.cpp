// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// AS-OP-006: this file compiles the public header of Options with no Boost include path.
#include "as/app/options.h"

namespace {

[[maybe_unused]] void useOptions(as::Options& options)
{
    options.add<int>("count", "help");
}

} // namespace
