// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// Harness self-check: fails with the expected diagnostic. The harness must accept it.
static_assert(sizeof(int) == 0, "expected failure");
int main()
{
    return 0;
}
