// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/version.h"

#include <gtest/gtest.h>

TEST(Version, Given_LibraryLinked_When_QueryingVersion_Then_ReturnsModuleVersion)
{
    EXPECT_EQ(as::version(), "0.1.0");
}
