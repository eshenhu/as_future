// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// One snippet per macro, so that each test compiles exactly one violation of the Attribute rules.
#include "as/attribute.h"

#include <utility>

namespace {

struct NotComparable
{
    int value = 0;
};

struct NotCopyable
{
    NotCopyable() = default;
    NotCopyable(NotCopyable&&) = default;
    bool operator==(const NotCopyable&) const = default;
};

struct NoDefault
{
    explicit NoDefault(int v)
        : value(v)
    {}
    bool operator==(const NoDefault&) const = default;
    int value;
};

[[maybe_unused]] void use([[maybe_unused]] as::Attribute<int>& attribute)
{
#if defined(ATTRIBUTE_NOT_EQUALITY_COMPARABLE)
    // AS-AB-001: T must be equality-comparable.
    as::Attribute<NotComparable> other;
#elif defined(ATTRIBUTE_NOT_COPY_CONSTRUCTIBLE)
    // AS-AB-001: T must be copy-constructible.
    as::Attribute<NotCopyable> other;
#elif defined(ATTRIBUTE_COPY_CONSTRUCT)
    // AS-AB-002: an Attribute is not copyable.
    as::Attribute<int> copy{attribute};
#elif defined(ATTRIBUTE_MOVE_CONSTRUCT)
    // AS-AB-002: an Attribute is not movable.
    as::Attribute<int> moved{std::move(attribute)};
#elif defined(ATTRIBUTE_COPY_ASSIGN)
    // AS-AB-002: an Attribute cannot be copy-assigned.
    as::Attribute<int> other;
    other = attribute;
#elif defined(ATTRIBUTE_MOVE_ASSIGN)
    // AS-AB-002: an Attribute cannot be move-assigned.
    as::Attribute<int> other;
    other = std::move(attribute);
#elif defined(ATTRIBUTE_NO_DEFAULT_CONSTRUCTOR)
    // AS-AB-002: the default constructor needs a default-initializable T.
    as::Attribute<NoDefault> other;
#else
#error "Define one of the snippet macros, see BUILD.bazel"
#endif
}

} // namespace
