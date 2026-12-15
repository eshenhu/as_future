// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// AS-CM-004: whenAll with no futures does not compile.
#include "as/composition.h"

#include <tuple>

void use(const as::Context& context)
{
    std::ignore = as::whenAll(context);
}
