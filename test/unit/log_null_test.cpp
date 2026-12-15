// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/log.h"

#include <gtest/gtest.h>

#include <string>

// AS-LG-009: this binary links //log:null as its backend, so the default sink discards every message.
TEST(NullBackend, Given_NullBackendLinked_When_Logging_Then_NothingIsWritten)
{
    as::log::setSink(nullptr);
    as::log::defaultContext().setLevel(as::log::Level::Verbose);

    ::testing::internal::CaptureStderr();
    as::log::fatal("discarded {}", 1);
    as::log::verbose("discarded {}", 2);
    const std::string output = ::testing::internal::GetCapturedStderr();

    EXPECT_TRUE(output.empty()) << output;
}
