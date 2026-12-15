# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu

"""Compile-fail tests: a snippet must NOT compile, and the diagnostic must match a pattern.

`as_compile_fail_test(name, src, pattern, deps)` compiles `src` with the C++ toolchain, flags and
dependencies of the build, and passes only if the compiler fails and its output matches the extended regular
expression `pattern` (grep -E, one line at a time). A snippet that compiles, or that fails for another reason, fails
the test. Put the rule ID in a comment of the snippet, so that `tools/check_spec.py` sees it.

The compile step is a build action that always succeeds and records the compiler's exit code and output in
`<name>_attempt.result`; a `sh_test` then judges that file (`//test/compile_fail:check_compile_fail.sh`).
"""

load("@rules_cc//cc:action_names.bzl", "CPP_COMPILE_ACTION_NAME")
load("@rules_cc//cc:find_cc_toolchain.bzl", "find_cpp_toolchain", "use_cc_toolchain")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//bazel:copts.bzl", "as_copts")

def _compile_attempt_impl(ctx):
    cc_toolchain = find_cpp_toolchain(ctx)
    feature_configuration = cc_common.configure_features(
        ctx = ctx,
        cc_toolchain = cc_toolchain,
        requested_features = ctx.features,
        unsupported_features = ctx.disabled_features,
    )
    compilation_context = cc_common.merge_cc_infos(
        cc_infos = [dep[CcInfo] for dep in ctx.attr.deps],
    ).compilation_context

    cpp = ctx.fragments.cpp
    variables = cc_common.create_compile_variables(
        feature_configuration = feature_configuration,
        cc_toolchain = cc_toolchain,
        source_file = ctx.file.src.path,
        output_file = "/dev/null",
        user_compile_flags = cpp.copts + cpp.cxxopts + ctx.attr.copts,
        include_directories = compilation_context.includes,
        quote_include_directories = compilation_context.quote_includes,
        system_include_directories = compilation_context.system_includes,
        framework_include_directories = compilation_context.framework_includes,
        preprocessor_defines = depset(
            transitive = [compilation_context.defines, compilation_context.local_defines],
        ),
    )
    command_line = cc_common.get_memory_inefficient_command_line(
        feature_configuration = feature_configuration,
        action_name = CPP_COMPILE_ACTION_NAME,
        variables = variables,
    )
    compiler = cc_common.get_tool_for_action(
        feature_configuration = feature_configuration,
        action_name = CPP_COMPILE_ACTION_NAME,
    )
    env = cc_common.get_environment_variables(
        feature_configuration = feature_configuration,
        action_name = CPP_COMPILE_ACTION_NAME,
        variables = variables,
    )

    result = ctx.actions.declare_file(ctx.label.name + ".result")
    ctx.actions.run_shell(
        mnemonic = "CompileFailAttempt",
        progress_message = "Compiling %s (expected to fail)" % ctx.file.src.short_path,
        inputs = depset(
            [ctx.file.src],
            transitive = [compilation_context.headers, cc_toolchain.all_files],
        ),
        outputs = [result],
        env = env,
        # The action itself never fails: the exit code and output are the result.
        command = 'out="$1"; shift; "$@" > "$out.log" 2>&1; rc=$?; { echo "exit=$rc"; cat "$out.log"; } > "$out"',
        arguments = [result.path, compiler] + command_line,
        use_default_shell_env = False,
    )
    return [DefaultInfo(files = depset([result]))]

as_compile_attempt = rule(
    implementation = _compile_attempt_impl,
    attrs = {
        "src": attr.label(allow_single_file = [".cpp"], mandatory = True),
        "deps": attr.label_list(providers = [CcInfo]),
        "copts": attr.string_list(),
    },
    fragments = ["cpp"],
    toolchains = use_cc_toolchain(),
)

def as_compile_fail_test(name, src, pattern, deps = [], copts = [], defines = [], **kwargs):
    """Declares a test that passes only if `src` fails to compile with a diagnostic matching `pattern`.

    Args:
      name: test name.
      src: the snippet, one .cpp file.
      pattern: grep -E expression that a line of the compiler's output must match. Cover every supported compiler,
        for example "constraints not satisfied|no matching function".
      deps: cc targets whose headers and defines the snippet uses.
      copts: flags added to the compile, for example "-Werror=unused-result".
      defines: macro names defined for this test (`-DNAME`). One source file can hold several snippets, each behind
        `#ifdef NAME`, with one test per snippet, so that exactly one violation is compiled at a time.
      **kwargs: passed to the test (tags, size, ...).
    """
    attempt = name + "_attempt"
    as_compile_attempt(
        name = attempt,
        src = src,
        deps = deps,
        copts = as_copts() + copts + ["-D" + d for d in defines],
        testonly = True,
    )
    native.sh_test(
        name = name,
        srcs = ["//test/compile_fail:check_compile_fail.sh"],
        args = ["fails", "$(location :%s)" % attempt, "'%s'" % pattern],
        data = [":" + attempt],
        **kwargs
    )

def as_compile_pass_test(name, src, deps = [], copts = [], defines = [], **kwargs):
    """Declares a test that passes only if `src` compiles. It is the counterpart of as_compile_fail_test: use it to show
    that a call which must stay legal (for example a dropped `then()` result) does compile, with the same flags.
    """
    attempt = name + "_attempt"
    as_compile_attempt(
        name = attempt,
        src = src,
        deps = deps,
        copts = as_copts() + copts + ["-D" + d for d in defines],
        testonly = True,
    )
    native.sh_test(
        name = name,
        srcs = ["//test/compile_fail:check_compile_fail.sh"],
        args = ["compiles", "$(location :%s)" % attempt],
        data = [":" + attempt],
        **kwargs
    )
