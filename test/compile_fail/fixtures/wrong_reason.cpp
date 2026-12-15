// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

// Harness self-check: fails to compile, but not with the expected diagnostic. The harness must reject it.
int main()
{
    return undeclaredIdentifier;
}
