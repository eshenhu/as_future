// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// The one platform file of the core that may use POSIX (instruction.md section 12).

#include "as/detail/thread_name.h"

#include <pthread.h>

#include <array>
#include <cstddef>

namespace as::detail {

namespace {

// Linux allows 16 bytes including the terminator; macOS allows more, so this size fits both.
constexpr std::size_t nameBufferSize = 64;

} // namespace

void setThisThreadName(const std::string& name) noexcept
{
#ifdef __APPLE__
    pthread_setname_np(name.c_str());
#else
    pthread_setname_np(pthread_self(), name.c_str());
#endif
}

std::string thisThreadName()
{
    std::array<char, nameBufferSize> buffer{};
    if (pthread_getname_np(pthread_self(), buffer.data(), buffer.size()) != 0) {
        return {};
    }
    return std::string{buffer.data()};
}

} // namespace as::detail
