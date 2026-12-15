// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// AS-CM-016: whenAny does not accept a nested future; the caller flattens it with unwrap(context) first.
#include "as/composition.h"

#include <tuple>
#include <utility>

void use(const as::Context& context, as::Future<as::Future<int>> nested)
{
    std::ignore = as::whenAny(context, std::move(nested));
}
