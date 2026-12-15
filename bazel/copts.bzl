# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu

"""Warning and hardening flags applied to every first-party target.

Use `as_copts()` and `as_linkopts()` in each `cc_library`/`cc_test`/`cc_binary` of this repository.
Warnings become errors with `--config=ci` (see `//bazel:warnings_as_errors`).
"""

_COMMON_COPTS = [
    "-Wall",
    "-Wextra",
    "-Wpedantic",
    "-Walloca",
    "-Wcast-qual",
    "-Wconversion",
    "-Wextra-semi",
    "-Wfloat-equal",
    "-Wformat=2",
    "-Wformat-security",
    "-Wnon-virtual-dtor",
    "-Wold-style-cast",
    "-Woverloaded-virtual",
    "-Wredundant-decls",
    "-Wshadow",
    "-Wsign-conversion",
    "-Wsuggest-override",
    "-Wundef",
    "-Wunused",
    "-Wzero-as-null-pointer-constant",
    "-Werror=format-security",
    # Hardening.
    "-fasynchronous-unwind-tables",
    "-fstack-protector-strong",
    "-fvisibility-inlines-hidden",
    "-fwrapv",
    "-D_GLIBCXX_ASSERTIONS",
]

_GCC_COPTS = [
    "-fstack-clash-protection",
    "-Wcast-align=strict",
    "-Wduplicated-branches",
    "-Wduplicated-cond",
    "-Wformat-signedness",
    "-Wimplicit-fallthrough=5",
    "-Wlogical-op",
    "-Wmaybe-uninitialized",
    "-Wnull-dereference",
]

_CLANG_COPTS = [
    "-Wcast-align",
    "-Wimplicit-fallthrough",
    "-Wunreachable-code-aggressive",
    # Lets one flag list serve several Clang versions.
    "-Wno-unknown-warning-option",
]

_WERROR_COPTS = [
    "-Werror",
    "-pedantic-errors",
]

_LINUX_LINKOPTS = [
    "-Wl,-z,relro",
    "-Wl,-z,now",
    "-Wl,-z,noexecstack",
]

def as_copts():
    """Returns the compiler flags for first-party targets."""
    return _COMMON_COPTS + select({
        "//bazel:gcc": _GCC_COPTS,
        "//bazel:clang": _CLANG_COPTS,
        "//conditions:default": [],
    }) + select({
        "//bazel:werror": _WERROR_COPTS,
        "//conditions:default": [],
    })

def as_linkopts():
    """Returns the linker flags for first-party targets."""
    return ["-fstack-protector-strong"] + select({
        "//bazel:linux": _LINUX_LINKOPTS,
        "//conditions:default": [],
    })
