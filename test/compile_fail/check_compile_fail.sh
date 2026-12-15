#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
#
# Judges the result file of a compile attempt (see bazel/compile_fail.bzl).
#   check_compile_fail.sh fails <result> <pattern>   passes only if the compiler failed and a line matches <pattern>
#   check_compile_fail.sh compiles <result>          passes only if the compiler succeeded
#   check_compile_fail.sh selftest                   checks that this script rejects bad attempts (see BUILD.bazel)

set -u

judge() {
    result="$1"
    pattern="$2"
    first="$(head -n 1 "$result")"
    if [ "$first" = "exit=0" ]; then
        echo "FAIL: the snippet compiled, but it must not." >&2
        return 1
    fi
    if ! tail -n +2 "$result" | grep -E -q -- "$pattern"; then
        echo "FAIL: the snippet failed to compile, but no diagnostic line matches: $pattern" >&2
        echo "----- compiler output -----" >&2
        tail -n +2 "$result" >&2
        return 1
    fi
    return 0
}

case "${1:-}" in
compiles)
    if [ "$(head -n 1 "$2")" = "exit=0" ]; then
        exit 0
    fi
    echo "FAIL: the snippet must compile, but it does not:" >&2
    tail -n +2 "$2" >&2
    exit 1
    ;;
fails)
    judge "$2" "$3"
    exit $?
    ;;
selftest)
    # $2: attempt that compiled, $3: attempt that failed for another reason, $4: attempt that fails as expected.
    if judge "$2" "static assertion failed|static_assert" 2>/dev/null; then
        echo "selftest: accepted a snippet that compiles" >&2
        exit 1
    fi
    if judge "$3" "static assertion failed|static_assert" 2>/dev/null; then
        echo "selftest: accepted a snippet that fails for another reason" >&2
        exit 1
    fi
    if ! judge "$4" "static assertion failed|static_assert"; then
        echo "selftest: rejected a snippet that fails as expected" >&2
        exit 1
    fi
    exit 0
    ;;
*)
    echo "usage: $0 fails <result> <pattern> | selftest <ok> <wrong-reason> <expected>" >&2
    exit 2
    ;;
esac
