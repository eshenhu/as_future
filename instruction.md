# as_future: instructions for contributors and AI agents

This file is the working agreement for everyone who changes this repository, human or AI. [AGENTS.md](AGENTS.md) points here.
The design is in [docs/plan.md](docs/plan.md), the vocabulary in [GLOSSARY.md](GLOSSARY.md), the recorded decisions in [docs/adr/](docs/adr/).

## 1. Scope and non-goals

- `as_future` is a clean-room, MIT-licensed C++20 library (namespace `as`): a non-blocking Future/Promise plus Context/Executor model for event-loop based programs.
- Non-goals: no blocking API anywhere (`get()`, `wait()`, `waitFor()`), no exceptions carried in futures, no I/O watches in the executor contract (POSIX signals are an optional interface, `SignalCapable`), no Windows/MSVC. Periodic and single-shot work on an executor uses `as::Timer`.
- Signals (`as::Signal`, `as::Subscription`, `as::Attribute`, `//:signal`) are many-shot notification, in contrast to the one-shot `Future`. They are a separate target, and `Context` has no registry for them ([ADR-0011](docs/adr/0011-signals-are-in-scope-with-lazy-pruning.md)).
- The application facade (`as::Application`, `as::Options`, `//app`) is an optional layer on top of the core. The core never depends on it, no Boost header is public, and POSIX signals live only in the asio adapter ([ADR-0012](docs/adr/0012-application-facade-and-posix-signals.md)).

## 2. Vocabulary and decisions

- Use the terms in `GLOSSARY.md` exactly, and avoid the words listed under `_Avoid_`.
- Check `docs/adr/` before reversing a recorded decision. Add an ADR for any new hard-to-reverse trade-off.
- `docs/plan.md` is the design. Observable behaviour is specified in [docs/spec.md](docs/spec.md) as rules with IDs (`AS-FP-007`). Change the spec first when behaviour changes, then the code.

## 3. Naming and style

- Files are snake_case (`as/future.h`, `src/event_loop.cpp`). Headers use `#pragma once`. Sources are `.cpp`, headers `.h`.
- Types are PascalCase, functions and variables camelCase, private/protected members use the `m_` prefix. UPPER_CASE is for macros only.
- Every file starts with the two-line MIT header:
  ```cpp
  // SPDX-License-Identifier: MIT
  // Copyright (c) 2026 eshenhu
  ```
- Formatting is `.clang-format`: LLVM base, 140 columns, 4-space indent, Allman braces for classes and functions. Run `clang-format -i` before committing.
- Public headers are documented with Doxygen blocks that use standard tags only (there is no Doxyfile with custom aliases):
  - `/** ... */` with ` * ` on each line, for classes and members. `///<` only for a trailing one-line member doc.
  - An explicit `@brief` with a short phrase ("Post a task to the executor."), a blank line, then a detail paragraph ("This method ...").
  - `@param`, `@p name`, `@return`, `@note`, `@warning`, `@see` and `@c code` where they apply; `@code{.cpp} ... @endcode` for usage examples on the class.
  - Thread-safety is stated once on the class with `@par Thread-safety`. A member that is the exception gets `@note This function is not thread-safe.` No `@threadsafe`/`@threadunsafe`-style aliases, and no `@since` or `@ingroup` until versions and groups exist.
  - No-op cases and contract violations are stated explicitly ("Stopping an executor that is not running is a no-op.", "Calling this from a task of the same executor is a contract violation."). The behaviour text follows `docs/spec.md`.
  - Headers that still use `///` prose are converted when a later change touches them.

## 4. Modern C++20 rules

- The language baseline is C++20 (`-std=c++20`). Do not use C++23 library features. `std::expected` is only declared in C++23 mode, and `std::move_only_function` is missing from libc++ 21 and 23, so the library has its own `as::Expected` and `as::MoveOnlyFunction` ([ADR-0007](docs/adr/0007-cpp20-baseline-own-expected-and-move-only-function.md)).
- Concepts and `requires` clauses instead of SFINAE. `if constexpr` instead of tag dispatch.
- `std::source_location`, `std::format`, `[[nodiscard]]` on anything whose result matters, `noexcept` on the public API wherever it is true.
- Rule of Zero. No raw `new`/`delete`. Prefer stack allocation and RAII, then `std::unique_ptr`, then `std::shared_ptr`.
- Const-correctness and `constexpr` where applicable. Prefer STL algorithms over raw loops.
- Prefer compile-time errors over runtime errors. Never silence the compiler: fix the warning or justify a narrow `NOLINT(check)` with a reason.

## 5. Ownership and cancellation invariants

Full text: `docs/plan.md` (Ownership and cancellation), `docs/lifetime.md`.

- A context owns an executor, a `std::stop_source` and the list of its `onStop` handlers ([ADR-0010](docs/adr/0010-onstop-is-owned-by-the-context.md)). It has no other registries. Pending work is owned by the shared state, then by the queued task.
- Each piece of work registers a `std::stop_callback` that destroys its callable (and captures) eagerly on stop.
- A stop callback never takes the shared-state mutex. A `stop_callback` is never destroyed while any mutex is held.
- Never invoke user callbacks while holding a lock. Weak back-references plus iterators are fragile, do not reintroduce them.
- `Context::reset()` is not thread-safe: no other member of the same context runs while it executes. `reset()` and `~Context()` run on the executor thread, or inline while the executor is not running; any other thread aborts while it runs. They also abort when called from a callable of the same context. The new state is installed before the old one is stopped, and everything a stop releases is released on the executor thread ([ADR-0009](docs/adr/0009-context-reset-runs-on-the-executor-thread.md)).
- There is no public `std::stop_token` and no abandonment signal in v1; `onStop(f)` is the only public cancellation hook.

## 6. Context rules

The lifecycle of a continuation is in [docs/lifetime.md](docs/lifetime.md).

- A `Context` has exactly one owner, normally a class member declared so that it is destroyed first. Never share one.
- Use `bind(f)` when a callback may arrive on any thread: it runs inline on the context's thread, otherwise it is posted. Use `bindDeferred(f)` to always defer.
- Use `onStop(f)` instead of hand-rolled cleanup tokens.
- Destroy or `reset()` context-owning objects on the context's executor thread, or while the executor is not running (for example after its thread was joined). Other threads abort ([ADR-0006](docs/adr/0006-context-stop-does-not-wait-for-running-callbacks.md), [ADR-0009](docs/adr/0009-context-reset-runs-on-the-executor-thread.md)).
- Never `reset()` or destroy a context from one of its own callables, including `onStop` handlers: it aborts. Do it after the callable returns, or from a task of a different context.
- `bind` wrappers may be copied and called from any thread. After stop, their captures are already gone.
- Mark every function that returns a new future `[[nodiscard]]`. Fire-and-forget is written `std::ignore = f();`.
- Classes that own threads take an injectable executor or `Thread`. The test runtime allows only one executor.
- Signal subscribers: keep a synchronous subscriber `noexcept` (`notify` is `noexcept`, so a throw terminates the process). A subscriber that captures `this` needs a `Subscription` member declared after the data it uses, or must be contextual (`subscribe(context, f)`), so that the stop of the context releases it. `subscribe(f)` is `[[nodiscard]]`: an ignored token ends the subscription at once. Never destroy a signal while another thread is inside one of its members.

## 7. Thread-safety contract and concurrency

- Contract violations abort in all build types through `as::assertThat`: a second continuation, fulfilling twice, a second future from one promise, use of a moved-from handle. There is no `tryFulfill()` ([ADR-0003](docs/adr/0003-contract-violations-abort-in-all-builds.md)).
- Every `Executor` is single-threaded. `then()` runs on the context's executor thread. Offload work with `execute(thread, f, args...)` on an `as::Thread`; there is no `ThreadPool` in v1.
- `map()` runs inline on the thread that fulfills the promise. Keep its callable `noexcept`, trivial and non-blocking. Use `then()` when the thread matters.
- Document and respect lock ordering. TSAN-clean is a requirement, not a goal.

## 8. Error handling

- Expected failures are values: `as::Expected<T, E>` plus `whenOk`.
- The library never throws. Client code may throw, and the executor's exception handler decides what happens (`docs/plan.md`, Exception handling).
- `as::assertThat`/`as::fail` for contract violations, `as::check` for recoverable diagnostics.

## 9. Testing

- Framework: GoogleTest/GMock. Catch2 is only for micro-benchmarks.
- Tests are named `Given_When_Then`. Each test names the spec rule it covers in a comment, for example `// AS-FP-007`. Rule IDs are never reused.
- Write the failing test first, see it fail for the expected reason, then make the smallest change that passes.
- Tests that drive the test runtime's events and time use the `as::testing::Test` fixture and `processEvents()`, never `sleep`. Tests that do not use that runtime may stay plain `TEST` or `::testing::Test`. The exception is code that needs a real `as::Thread` (such as `execute(thread, ...)`): the test runtime allows only one executor, so those tests run under the default runtime, as `thread_test.cpp` does. Mocked async interfaces use `TestPromise`/`ReturnFuture()`, lifetimes are checked with the tracers.
- Rules tagged _(compile-fail)_ get a compile-fail test in `test/compile_fail/`: `as_compile_fail_test(name, src, pattern, deps, copts)` from `//bazel:compile_fail.bzl` compiles the snippet with the build's toolchain and passes only if compilation fails and a diagnostic line matches `pattern` (`grep -E`). Write a pattern that names the function or concept and holds on GCC 13, Clang 18 and Homebrew LLVM (alternatives with `|`), cite the rule ID in the snippet, and keep the `static_assert(!requires {...})` in the unit test too. Several snippets of one area may share a source file behind `#ifdef` cases (`defines = [...]`, one test per case, so exactly one violation is compiled); `as_compile_pass_test` is the counterpart that must compile (for example a dropped `then()` result under `-Werror=unused-result`). `harness_selftest` proves the judge rejects a snippet that compiles and one that fails for another reason.
- Contract violations get death tests. Real-thread behaviour gets stress tests in `test/stress/` (`stress.h`): they derive from `as::stress::StressTest` (default runtime, one clean runtime generation per test), use real `as::Thread`s for executors and `runConcurrently(...)` for the racing actors (one thread each, released together by a gate, joined before it returns), and synchronise with joins and gates only, never `sleep`. Run `as::stress::kRounds` rounds so that a test ends within a few seconds under `--config=tsan`; check outcomes with counters and `weak_ptr` observers (a capture is released once its `weak_ptr` is expired), and destroy contexts after their `Thread` is joined. They run in every CI job, so the TSAN job needs no extra setup.
- A benchmark is a `testonly` `cc_binary` in `benchmark/`, depending on `@catch2//:catch2_main`. Group the cases with `TEST_CASE` tags and time the work with `BENCHMARK`. `bazel test //...` builds it and does not run it. Run it with `bazel run --config=opt //benchmark:<name> -- --benchmark-samples 10`.
- Before merging, run the sanitizer configs (section 11).

## 10. Bazel conventions

- Bazel 8 with Bzlmod (`.bazelversion` pins the exact version). Bazel is the only build system: no CMake.
- Every first-party `cc_*` target sets `copts = as_copts()` and, for binaries and tests, `linkopts = as_linkopts()` from `//bazel:copts.bzl`.
- Signals (`Signal`, `Subscription`, `Attribute`) are the `cc_library` `//:signal`, which depends on `:context` and `:future`. `//:as` does not list it: a program that uses signals depends on `//:signal` itself.
- The application facade (`Application`, `Options`) is `//app`. `//:as` does not depend on it. `@boost.program_options` is an implementation dependency of `//app` only, so no public header of `//app` includes a Boost header and a user of the target gets no Boost include path. POSIX signal handling stays in `//adapters/asio` (`SignalCapable` on `AsioExecutor`); `//app` uses that interface and includes no POSIX header.
- One `cc_library` per public header group. Explicit `hdrs`/`srcs` lists, no `glob` across packages. Test helpers are `testonly`.
- Logging goes through `//log:api` (`as/log/log.h`). The core target `//:as` depends on it and never on a backend. A program, test or example that logs must also depend on `//log:backend`, a `label_flag` that selects the default sink (`//log:spdlog` by default, or `--//log:backend=//log:stderr` / `//log:null`); exactly one backend may be linked. Death tests must not read the abort message from the backend: install `stderr_test_sink.h` in the fixture, or they fail under `//log:null`.
- spdlog formats with `std::format`, never fmt: `.bazelrc` sets `--@spdlog//:use_fmt=false`, and `//log:spdlog` refuses to compile otherwise. A project that depends on `//log:spdlog` must pass the same flag.
- Each thread's executor is created by the runtime factory. Without `as::Runtime::initialize()`, it is the default factory, selected by `//executor:default_factory`, a `label_flag` wired like `//log:backend`: the core declares the factory hook, and each factory target (`//executor:event_loop`, and `//adapters/asio:factory`) defines it with `alwayslink = True`. A program or test that uses `Executor::thisThread()` must depend on `//executor:default_factory`; forgetting it is a link error, and exactly one factory may be linked. Select another with `--//executor:default_factory=//executor:event_loop`. The flag defaults to `//adapters/asio:factory` (AS-RT-008). `//:as` never depends on the flag, because the asio factory depends on `//:as` (that would be a cycle).
- The core target `//:as` never includes asio headers. Asio is only allowed under `//adapters/asio`; `//test/build:core_has_no_asio_test` checks the core's dependencies. Depend on `@asio//:asio_no_openssl`, never on `@asio`, which builds OpenSSL.
- Header-only first-party libraries carry `tags = ["no-clang-tidy-headers"]`, because clang-tidy would otherwise lint each header as its own translation unit.
- Dependencies come from the BCR. The only exception is `bazel_clang_tidy` (dev dependency, pinned by commit; see the comment in `MODULE.bazel` before moving it).

## 11. Commands

```sh
bazel test //... --config=ci                         # build + test, warnings are errors
bazel test //... --config=ci --config=asan --config=ubsan
bazel test //... --config=ci --config=tsan
bazel build //... --config=ci --config=clang-tidy    # needs clang-tidy on PATH
git ls-files -z -- '*.h' '*.cpp' | xargs -0 clang-format -i
python3 -m unittest discover -s tools                # tests of the repo tooling
python3 tools/check_spec.py                          # spec IDs are valid, tests reference existing rules
python3 tools/check_api_reference.py                 # Doxygen HTML names the public API, not detail or testing
bazel run --config=opt //benchmark:executor_throughput -- --benchmark-samples 10   # Catch2 benchmarks, not run by `bazel test`
# the other benchmarks: //benchmark:async_paths, //benchmark:diagnostics_overhead
```

- Benchmarks live in `benchmark/` (Catch2, a dev dependency): `executor_throughput`, `async_paths` and `diagnostics_overhead`. `bazel test //...` builds them so that they do not rot, and never runs them. Run them with `--config=opt` on an idle machine; select cases by tag (`"[eventloop]"`, `"[asio]"`, `"[immediate]"`, `"[delayed]"`, `"[then]"`, `"[map]"`, `"[bind]"`, `"[composition]"`, `"[signal]"`, `"[diagnostics]"`). The executor throughput benchmark disables the slow-task checks, so that number is about the queue; `diagnostics_overhead` runs the same batch with the checks off and on.
- The example `//examples:application` is a `testonly` `cc_binary`. `bazel test //...` builds it and does not run it. Run it with `bazel run //examples:application`.
- Select a compiler with `--repo_env=CC=clang-18 --repo_env=CXX=clang++-18`. Minimum toolchains: GCC 13 and Clang 17. AppleClang is not supported: its libc++ is not tested.
- Verified so far: Homebrew LLVM 23.1.6 on macOS (ci, asan+ubsan and tsan configs). GCC 13 and Clang 17/18 on Linux are only checked by CI once the repository has a remote.
- **macOS toolchain: Homebrew LLVM** (`brew install llvm`). Put this in an untracked `user.bazelrc` at the repo root (it also gives the tidy action the right `clang-tidy`):
  ```
  build --repo_env=CC=/opt/homebrew/opt/llvm/bin/clang
  build --repo_env=CXX=/opt/homebrew/opt/llvm/bin/clang++
  build --action_env=PATH=/opt/homebrew/opt/llvm/bin:/usr/bin:/bin:/usr/sbin:/sbin
  # Pin the SDK by its stable symlink, or Bazel reports "absolute path inclusion(s) found".
  build --copt=-isysroot/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
  build --host_copt=-isysroot/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
  build --linkopt=-isysroot/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
  build --host_linkopt=-isysroot/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
  # Use the libc++ that ships with this LLVM, not the one in the SDK.
  build --cxxopt=-stdlib=libc++
  build --host_cxxopt=-stdlib=libc++
  build --linkopt=-stdlib=libc++
  build --host_linkopt=-stdlib=libc++
  build --linkopt=-L/opt/homebrew/opt/llvm/lib/c++
  build --linkopt=-Wl,-rpath,/opt/homebrew/opt/llvm/lib/c++
  build --host_linkopt=-L/opt/homebrew/opt/llvm/lib/c++
  build --host_linkopt=-Wl,-rpath,/opt/homebrew/opt/llvm/lib/c++
  ```
  After upgrading LLVM, run `bazel fetch --configure --force`. Bazel caches the compiler's include directories and fails with "absolute path inclusion(s)" until you do. Restore `MODULE.bazel.lock` afterwards (`git checkout -- MODULE.bazel.lock`), because that command adds unrelated entries to it.
- CI (`.github/workflows/`): Linux GCC 13 and Clang 18, ASAN+UBSAN and TSAN on Linux, macOS with Homebrew LLVM. clang-format and clang-tidy run on Linux only.

## 12. Portability (Linux and macOS)

- Core code uses only `<thread>`, `<chrono>`, `<mutex>`, `<atomic>` and friends. No POSIX-only headers outside adapters.
- One exception: a single platform file in `src/` may use POSIX to name threads (`pthread_setname_np`, with its Linux and macOS variants): `src/thread_name.cpp`. No header includes POSIX headers, so the public API stays std-only.
- The minimum macOS version is 13.3 (`--macos_minimum_os` in `.bazelrc`). libc++ marks the floating-point `std::to_chars`, which `std::format` needs, as introduced in macOS 13.3, so `std::format` does not compile for an older deployment target. This holds for LLVM's libc++ as well as Apple's. Bazel's default target is 10.11, and LLVM 23's libc++ also rejects anything below 11.0. Do not lower the floor, and do not silence the availability check with `_LIBCPP_DISABLE_AVAILABILITY`.
- POSIX signal handling (`SignalCapable`) lives only in the asio adapter. `//app` is optional: the core never depends on it, and it is the only target that may depend on Boost (`program_options`). No public header includes a POSIX or Boost header.
- On macOS `pthread_setname_np` names only the calling thread, so threads name themselves from inside the worker.
- libc++ lacks `std::atomic<std::shared_ptr>`: use a mutex-guarded `shared_ptr`.

## 13. Pull request checklist

- [ ] Code formatted (`clang-format`), `clang-tidy` clean.
- [ ] Tests added first, and they pass with `--config=ci`, `asan+ubsan` and `tsan`. A _(compile-fail)_ rule has a `test/compile_fail` test, and a rule that needs real threads has a `test/stress` test.
- [ ] A new benchmark is a `testonly` binary under `benchmark/`. `bazel test //...` builds it and does not run it.
- [ ] Docs updated (`docs/plan.md`, `GLOSSARY.md`, an ADR if a hard-to-reverse decision was made).
- [ ] CHANGELOG entry.
- [ ] Commit messages follow `type(scope): description` and say why, what changed and how it was verified.
