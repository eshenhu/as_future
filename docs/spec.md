# as_future behaviour specification

- **Status:** Current. Rule IDs are stable. A removed rule keeps its number and is marked _(withdrawn)_.
- **Glossary:** [GLOSSARY.md](../GLOSSARY.md). **Decisions:** [adr/](adr/). **Design:** [plan.md](plan.md).

This document is the behaviour contract ([ADR-0001](adr/0001-clean-room-reimplementation.md)). Code and tests are written against these rules.

## How to read this spec

- **Rule IDs** have the form `AS-XX-NNN`, where `XX` is the area code. IDs are never reused. A removed rule keeps its number and is marked _(withdrawn)_.
- **MUST**, **MUST NOT** and **MAY** are used as in RFC 2119. "Aborts" means: logs through `as::assertThat`/`as::fail` and terminates the process in every build type ([AS-AT-001](#assertions-and-contract-violations)).
- **Tests reference rules** by writing the ID in a comment above the test, for example `// AS-FP-007`. `tools/check_spec.py` verifies that every referenced ID exists and that IDs are unique and well-formed.
- Terms such as _fulfilled_, _ready_, _broken_, _continuation_ and _stop_ are used exactly as defined in `GLOSSARY.md`.
- Every rule is observable from the public API (or from the build, for rules marked _(build)_), so it can be covered by a test.

| Area | Code | Area | Code |
|---|---|---|---|
| Assertions and contract violations | `AT` | Context | `CX` |
| Move-only function | `MF` | Composition and `execute` | `CM` |
| Expected | `ER` | Executor | `EX` |
| Logging | `LG` | Runtime | `RT` |
| Future and Promise | `FP` | Thread | `TH` |
| Broken promise | `BK` | ThreadPool _(withdrawn)_ | `TP` |
| `whenOk` and Expected futures | `WO` | Testing library | `TS` |
| Timer | `TM` | Signal | `SG` |
| Subscription | `SB` | Attribute | `AB` |
| POSIX signals | `PS` | Application | `AP` |
| Options | `OP` | | |

## Assertions and contract violations

- **AS-AT-001** `as::assertThat(cond, fmt, args...)` does nothing when `cond` is true. When `cond` is false it logs the formatted message at level Fatal and then terminates the process (`std::abort`), in every build type.
- **AS-AT-002** `as::fail(fmt, args...)` always logs at level Fatal and terminates the process.
- **AS-AT-003** `as::check(cond, fmt, args...)` returns `cond`. When `cond` is false it logs at level Error and returns `false`; it never terminates.
- **AS-AT-004** The logged location (file, line, function) is the location of the call to `assertThat`/`fail`/`check`, not a location inside the library.
- **AS-AT-005** The format string is checked at compile time: a format string that is invalid for its arguments does not compile.
- **AS-AT-006** There is no build option, macro or runtime switch that disables the termination in `assertThat` and `fail`. [ADR-0003]
- **AS-AT-007** Every behaviour that this spec calls a _contract violation_ is detected through `as::assertThat` or `as::fail`.
- **AS-AT-008** `as::assertThat` and `as::fail` flush the message to the active sink before terminating, so the message is visible to every sink that writes synchronously.

## Move-only function

`as::MoveOnlyFunction<R(Args...)>` is the type behind `Executor::Task` (`MoveOnlyFunction<void()>`).

- **AS-MF-001** A `MoveOnlyFunction` can hold any callable that is invocable with `Args...` and convertible to `R`, including callables that are only movable (for example a lambda capturing a `std::unique_ptr`).
- **AS-MF-002** A default-constructed or moved-from `MoveOnlyFunction` is empty. `explicit operator bool` is `false` for an empty function and `true` otherwise.
- **AS-MF-003** Invoking an empty `MoveOnlyFunction` is a contract violation.
- **AS-MF-004** `operator()` forwards its arguments to the stored callable and returns its result. An exception thrown by the callable propagates to the caller of `operator()`.
- **AS-MF-005** Moving a `MoveOnlyFunction` never throws and transfers the callable. The source is empty afterwards.
- **AS-MF-006** Strong exception guarantee: if constructing a `MoveOnlyFunction` from a callable throws (for example in the callable's move constructor), no `MoveOnlyFunction` is created, and every object that was constructed during the attempt is destroyed.
- **AS-MF-007** Destroying a `MoveOnlyFunction` destroys the stored callable, and so releases its captures, exactly once.
- **AS-MF-008** A callable that is nothrow-move-constructible and no larger than three pointers is stored inline, without a heap allocation.
- **AS-MF-009** A `MoveOnlyFunction` is not copyable: copy construction and copy assignment do not compile. _(compile-fail)_

## Expected

`as::Expected<T, E = as::Failure>` is API-compatible with `std::expected<T, E>` so it can become an alias under C++23.

- **AS-ER-001** `Expected<T, E>` holds either a value of `T` or an error of `E`. `has_value()` and `explicit operator bool` tell which. `Expected<void, E>` is supported.
- **AS-ER-002** `value()`, `error()`, `operator*`, `operator->`, `value_or()`, `and_then()`, `or_else()`, `transform()` and `transform_error()` have the meaning they have in `std::expected` (C++23).
- **AS-ER-003** Calling `value()`, `operator*` or `operator->` on an Expected that holds an error, or `error()` on one that holds a value, is a contract violation. The library never throws `bad_expected_access`.
- **AS-ER-004** `as::Failure` is an empty tag type. `Expected<T>` means `Expected<T, as::Failure>`.
- **AS-ER-005** `as::Unexpected` has the semantics of `std::unexpected`. `Expected<T>{as::Unexpected{as::Failure{}}}` is an Expected that holds a failure.
- **AS-ER-006** Two Expected values compare equal when both hold equal values, or both hold equal errors.

## Logging

- **AS-LG-001** The levels, from most to least severe, are Fatal, Error, Warn, Info, Debug, Verbose.
- **AS-LG-002** `as::log::fatal`, `error`, `warn`, `info`, `debug` and `verbose` take a format string and arguments, format them with `std::format`, and capture the caller's `std::source_location`.
- **AS-LG-003** A log context is defined once with `AS_LOG_DEFINE_CONTEXT(name, id, desc)`, where `id` is a short identifier and `desc` a description, and declared in other files with `AS_LOG_USE_CONTEXT(name)`. A log call logs under the context that is passed to it as its first argument: `as::log::info(name, "fmt", args...)`.
- **AS-LG-004** Every log context has its own runtime level filter. A message less severe than the filter of its context is neither formatted nor delivered to the sink.
- **AS-LG-005** The sink receives, for every delivered message, the log context, the level, the source location and the formatted message.
- **AS-LG-006** `as::log::setSink()` replaces the sink at runtime. A message logged after `setSink()` returns goes to the new sink only. It is safe to call from any thread while other threads log.
- **AS-LG-007** The library logs under its own log context with id `ASFT`. `as::log::libraryContext()` returns it, so a client can change its filter level.
- **AS-LG-008** Logging a message at level Fatal does not terminate the process by itself.
- **AS-LG-009** The default sink is chosen at build time by `//log:backend`: `spdlog` (default), `stderr` or `null`. The `null` sink discards every message. _(build)_
- **AS-LG-010** The core target `//:as` depends on `//log:api` only, never on a backend. _(build)_
- **AS-LG-011** _(withdrawn)_ Logging behaviour is the rules AS-LG-001 to AS-LG-010 and AS-LG-012 to AS-LG-015.
- **AS-LG-012** Every log function also has a form without a context argument, `as::log::info("fmt", args...)`. It logs under the default log context, which has the id `DFLT` and the description `default`. `as::log::defaultContext()` returns it.
- **AS-LG-013** A new log context starts with the filter level Info, so Debug and Verbose messages are not delivered until the level is raised. `Context::level()` returns the filter and `Context::setLevel()` changes it; both are safe to call from any thread.
- **AS-LG-014** `as::log::setSink(nullptr)` restores the default sink of the backend (AS-LG-009).
- **AS-LG-015** `Sink::flush()` writes out every message that the sink still buffers; the default implementation does nothing, so a sink that writes synchronously need not override it. `as::log::flush()` calls it on the active sink.

## Future and Promise

- **AS-FP-001** `Promise<T>` and `Future<T>` are copyable handles. All copies of a `Promise`, and all copies of a `Future`, refer to one shared one-shot state.
- **AS-FP-002** A default-constructed `Promise<T>` creates a new pending state.
- **AS-FP-003** `fulfill(value)` stores the value and makes the state ready. `Promise<void>::fulfill()` does the same without a value. Both are `const`.
- **AS-FP-004** `promise(value)` is equivalent to `promise.fulfill(value)`, and `promise()` to `promise.fulfill()` for `Promise<void>`, so a promise can be passed as a callback.
- **AS-FP-005** Fulfilling a promise a second time, through any handle, is a contract violation.
- **AS-FP-006** `Promise::future()` returns the future of the state. Calling it a second time, through any handle, is a contract violation.
- **AS-FP-007** `Future::then(context, f)` returns a `Future<U>`, where `U` is the result type of `f`. It runs `f` exactly once, with the value of the future, on the executor thread of `context`.
- **AS-FP-008** `f` is always invoked through the executor of the context, never inline: not from `then()` when the future is already ready, and not from `fulfill()`.
- **AS-FP-009** The order of `then()` and `fulfill()` does not matter. A continuation attached before the value arrives, and one attached after, both run once with the same value.
- **AS-FP-010** For `Future<T>` with non-void `T`, `f` is invocable with exactly one argument of type `T` (by value, `const T&` or `T&&`); for `Future<void>`, `f` is invocable with no arguments. Any other callable does not compile. _(compile-fail)_
- **AS-FP-011** The value is moved into `f`. A move-only `T` is supported.
- **AS-FP-012** If `f` returns `void`, `then()` returns `Future<void>`. If `f` returns `Future<U>`, `then()` returns `Future<Future<U>>`.
- **AS-FP-013** A future has at most one continuation, installed with `then()` or `map()`. A second `then()` or `map()` on the same state, through any handle, is a contract violation.
- **AS-FP-014** Continuations can be chained: `a.then(c, f1).then(c, f2)` runs `f2` after `f1`, with the result of `f1`, each on the executor of its own context.
- **AS-FP-015** Two continuations bound to the same context run in the order in which their futures were fulfilled.
- **AS-FP-016** `Future<T>` is implicitly constructible from a `T`, giving a ready future (`as::Future<int> f = 42;`). `Future<void>{}` is ready. Attaching `then()` to a ready future still posts to the executor (AS-FP-008).
- **AS-FP-017** `Future<Future<U>>` can be constructed ready from an inner `Future<U>`.
- **AS-FP-018** `Future<Future<U>>::then(context, f)` invokes `f` with a `U`, on the executor of `context`, once the inner future is ready.
- **AS-FP-019** `Future<Future<U>>::unwrap(context)` returns a `Future<U>` that becomes ready after the inner future is ready, by hopping through `context`.
- **AS-FP-020** `Future::map(f)` returns a `Future<U>`, where `U` is the result type of `f`. It runs `f` inline, on the thread that fulfills the upstream promise. If the upstream is already ready when `map()` is called, `f` runs inline on the calling thread, before `map()` returns.
- **AS-FP-021** A `map()` after a `then()` runs on the executor thread of the context of that `then()`.
- **AS-FP-022** `map(f)` requires `f` to be `noexcept`-invocable: a callable that is not does not compile. _(compile-fail)_
- **AS-FP-023** `Future` has no `get()`, `wait()` or `waitFor()`, not even in test-only targets. _(compile-fail)_ [ADR-0004]
- **AS-FP-024** Using a moved-from `Promise` or `Future` for anything other than assignment or destruction is a contract violation.
- **AS-FP-025** Promises and futures are thread-safe as long as no contract in this section is violated: any thread can fulfill a promise or attach a continuation, concurrently, and the continuation receives the value exactly once.
- **AS-FP-026** No continuation, inline or context-bound, runs while the shared-state mutex is held. A continuation may destroy the last remaining handle of its own source state, and may call other futures and promises, without deadlocking.
- **AS-FP-027** `Promise::future()`, and every function that creates a future (`whenAll`, `whenAny`, `makeTimeout`, `expiresIn`, `execute`, `Context::bind`, `Context::bindDeferred`), is `[[nodiscard]]`. `then()`, `map()` and `whenOk()` are not. _(compile-fail, with `-Werror=unused-result`)_
- **AS-FP-028** Destroying every `Future` handle of a state after a continuation was attached does not cancel the continuation.

## Broken promise

A state is _broken_ when it can never become ready. This is internal: users never see an error value. There is no abandonment signal in v1 (AS-BK-008 to AS-BK-013 are withdrawn, [ADR-0009](adr/0009-context-reset-runs-on-the-executor-thread.md)).

- **AS-BK-001** When the last `Promise` handle of a pending state is destroyed unfulfilled, the state is broken. A continuation attached to it is never invoked, and it and its captures are released.
- **AS-BK-002** Breaking propagates down a chain: with `a.then(c, f1).then(c, f2)`, breaking `a` releases `f1`, `f2` and their captures, and neither runs.
- **AS-BK-003** When a context stops before a pending continuation has run, the continuation is not invoked and its captures are released at the moment of the stop, on the thread that stops the context (AS-CX-028), even if a task for it is still queued. The output promise of the continuation is destroyed unfulfilled, so downstream is broken (AS-BK-002). [ADR-0009]
- **AS-BK-004** If the callable of a continuation throws, the output promise is destroyed unfulfilled, so downstream is broken. The exception then goes to the exception handler of the executor (AS-EX-016).
- **AS-BK-005** A stop never overlaps a running callback of the same context, because `reset()` and `~Context()` abort off the executor thread while it runs (AS-CX-025) and from inside a callback of the context (AS-CX-026). A callback that is running therefore completes and fulfills its output promise normally. [ADR-0009]
- **AS-BK-006** After a value was delivered and its continuation task was posted, destroying the source state does not retract the task. The continuation still runs, unless its context stops first.
- **AS-BK-007** Attaching a continuation to a state that is already broken releases the callable promptly without invoking it, and the returned future is broken.
- **AS-BK-008** _(withdrawn)_ `Promise::stopToken()` is not part of this version. There is no abandonment signal. [ADR-0009]
- **AS-BK-009** _(withdrawn)_ See AS-BK-008.
- **AS-BK-010** _(withdrawn)_ See AS-BK-008.
- **AS-BK-011** _(withdrawn)_ See AS-BK-008.
- **AS-BK-012** _(withdrawn)_ See AS-BK-008.
- **AS-BK-013** _(withdrawn)_ See AS-BK-008.
- **AS-BK-014** There is no `Future::cancel()`.
- **AS-BK-015** When breaking a state releases a downstream continuation that belongs to another context, that continuation and its captures are destroyed on the executor thread of its own context, from a task posted to that executor. When the downstream context runs on the breaking thread, or its executor is the one the breaking thread owns (`Executor::thisThread()`), or the downstream context stopped already, the release is inline. [ADR-0009]
- **AS-BK-016** `map()` continuations have no context. When their state is broken, their captures are destroyed on the thread that breaks the chain, so `map` callables must have thread-agnostic captures. [ADR-0009]

## `whenOk` and Expected futures

- **AS-WO-001** `FutureExpected<T, E = as::Failure>` is `Future<Expected<T, E>>`, and `PromisedExpected<T, E = as::Failure>` is `Promise<Expected<T, E>>`. A `FutureExpected<int>` can be initialised from an `int`, giving a ready future that holds a value.
- **AS-WO-002** `Future<Expected<T, E>>::whenOk(context, f)` invokes `f`, on the executor of `context`, only when the future holds a value, passing it the value (no argument for `Expected<void, E>`).
- **AS-WO-003** When the future holds an error, `f` is not invoked and the error is forwarded unchanged to the future returned by `whenOk()`.
- **AS-WO-004** `f` returns `Expected<U, E>` or `Future<Expected<U, E>>`, with the same `E` as the source. Any other return type does not compile. _(compile-fail)_
- **AS-WO-005** For `f` returning `Expected<U, E>`, `whenOk()` returns `Future<Expected<U, E>>`. For `f` returning `Future<Expected<U, E>>`, it returns `Future<Future<Expected<U, E>>>`, as `then()` would.
- **AS-WO-006** `Future<Future<Expected<T, E>>>::whenOk(context, f)` unwraps the inner future first, then behaves as AS-WO-002 and AS-WO-003.
- **AS-WO-007** `whenOk()` exists only for futures of Expected (and nested futures of Expected); on any other future it does not compile. _(compile-fail)_
- **AS-WO-008** `whenOk()` is a continuation: it follows AS-FP-013 (a second call is a contract violation) and AS-FP-008 (never inline).

## Context

- **AS-CX-001** `Context()` binds to `Executor::thisThread()`. `Context(executor)` binds to the given executor. Constructing with a null executor is a contract violation.
- **AS-CX-002** `Context` is neither copyable nor movable. _(compile-fail)_
- **AS-CX-003** Destroying a context stops it: everything bound to it is invalidated (see _Stop_ in `GLOSSARY.md`).
- **AS-CX-004** `executor()` returns the executor the context is bound to, and `isThisThread()` returns what `executor()->isThisThread()` returns (AS-EX-014).
- **AS-CX-005** _(withdrawn)_ `Context::stopToken()` is not part of this version. `onStop()` is the only public cancellation hook. [ADR-0009]
- **AS-CX-006** `post(task)` posts to the executor, never runs the task inline, and runs tasks in the order posted.
- **AS-CX-007** If the context stops before a posted task ran, the task is not invoked and its captures are released at the stop.
- **AS-CX-008** `post(delay, task)` behaves as `post(task)` and follows the delay rules of AS-EX-004, with the same stop rule as AS-CX-007.
- **AS-CX-009** `reset()` is equivalent to destroying the context and creating a new one on the same executor. Tasks posted after `reset()` run normally.
- **AS-CX-010** `reset()` is not thread-safe: while it executes, no other member function of the same context may be called. This is documented and covered by TSAN tests, not detected. [ADR-0009]
- **AS-CX-011** `bind(f)` returns a wrapper that takes the arguments of `f` and returns `Future<std::optional<R>>`, where `R` is the result type of `f`, or `std::monostate` when `R` is `void`. When `f` returns a `Future<U>`, the result is flattened to `Future<std::optional<U>>` (`U` replaced by `std::monostate` when it is `void`), ready when the future of `f` is ready; if that future is broken, the returned future is broken.
- **AS-CX-012** Calling the wrapper from the context's executor thread (`isThisThread()`) runs `f` synchronously inside the call. The returned future is already ready with the result.
- **AS-CX-013** Calling the wrapper from any other thread posts `f` to the executor. The returned future becomes ready, with the result, after `f` ran.
- **AS-CX-014** After the context stopped, the wrapper does nothing and returns a future that is already ready with `std::nullopt`.
- **AS-CX-015** When the context stops, the callable behind `bind(f)` or `bindDeferred(f)` and its captures are destroyed immediately, even when calls are still queued. A queued call skipped by the stop does nothing, and for `bind` its future becomes ready with `std::nullopt`.
- **AS-CX-016** Wrappers from `bind` and `bindDeferred` are copyable and callable any number of times, from any thread. All copies share one callable.
- **AS-CX-017** Destroying every copy of a wrapper does not cancel calls that are already queued. Only a stop does.
- **AS-CX-018** `bindDeferred(f)` returns a wrapper with the parameters of `f`. Every call posts `f` to the executor, also when made on the context's thread, and returns `void`.
- **AS-CX-019** After the context stopped, a `bindDeferred` wrapper does nothing. It follows AS-CX-015, AS-CX-016 and AS-CX-017.
- **AS-CX-020** `onStop(f)` returns `void`. The context keeps `f`, and `f` runs once, on the thread that resets or destroys the context (the executor thread while it runs, AS-CX-025), after everything bound to the context was released, in registration order. `f` and its captures are released right after it ran. A handler cannot be unregistered. [ADR-0009] [ADR-0010]
- **AS-CX-021** _(withdrawn)_ There is no `StopCallback` in v1: `onStop(f)` returns `void` and a handler cannot be cancelled. A cancellable variant can be added later under a new name. [ADR-0010]
- **AS-CX-022** Stopping a context never races with a running callback of that context (AS-BK-005): off the executor thread while the executor runs, `reset()` and `~Context()` abort (AS-CX-025). Owners whose callbacks capture `this` must therefore be destroyed on the executor thread of the context, or while the executor is not running (for example after its thread was joined). [ADR-0006] [ADR-0009]
- **AS-CX-023** _(withdrawn)_ `ThreadPool` is not part of v1, so there is nothing a `Context` could wrongly bind to (AS-TP-001).
- **AS-CX-024** _(withdrawn)_ A context binds callables with `bind(f)` and `bindDeferred(f)` only (AS-CX-011, AS-CX-018) and keeps no inventory of that work. [ADR-0002] [ADR-0009]
- **AS-CX-025** `reset()` and `~Context()` are contract violations when `executor()->isRunning()` is true (AS-EX-022) and the caller is not the executor's thread. In every other case they run inline on the calling thread: on the executor thread, or while the executor is not running. [ADR-0009]
- **AS-CX-026** `reset()` and `~Context()` called from inside a callable of the same context (`post`, `post(delay, ...)`, `bind`, `bindDeferred`, a `then` continuation of the context, or an `onStop` handler) are contract violations. Resetting or destroying a different context from a callable is allowed. [ADR-0009]
- **AS-CX-027** `reset()` installs the new state first and then stops the old one, so work that an `onStop` handler or a destructor registers on the context during the stop belongs to the new generation and runs normally. [ADR-0009]
- **AS-CX-028** Everything a stop releases is released on the thread that stops the context: the callables and captures of `post`, `bind`, `bindDeferred` and `then`, and the `onStop` handlers. By AS-CX-025 that is the executor thread while the executor runs. [ADR-0009]
- **AS-CX-029** A `Context` binds only to executors that run all tasks on a single thread (AS-EX-001). `AsioExecutor` owns its `io_context` and drives it only from `run()` and `poll()`; running the `io_context` returned by `ioContext()` from other threads is a contract violation. [ADR-0009]
- **AS-CX-030** If `f` throws when called through a `bind(f)` or `bindDeferred(f)` wrapper, the exception is not caught by the library. On the inline path (AS-CX-012) it leaves the wrapper call and reaches the caller, and no future is returned. On the posted path (AS-CX-013) it reaches the exception handler of the executor (AS-EX-016), and the returned future of `bind` is broken (AS-BK-004).
- **AS-CX-031** The wrapper of `bind(f)` is callable with any arguments that `f` accepts. On the inline path (AS-CX-012) the arguments are forwarded to `f`. On the posted path (AS-CX-013) the wrapper stores a decayed copy of each argument, and `f` receives these copies as lvalues, so a parameter of `f` that takes an lvalue reference refers to the stored copy, never to the caller's object. A call that `f` does not accept in both ways does not compile.

## Composition and `execute`

Throughout this section a "result" of a `Future<void>` is `std::monostate`. In v1, `whenAll` and `whenAny` are variadic only; vector overloads are post-v1. `makeTimeout` and `expiresIn` are future composition helpers in this section. They fulfill a future. They are not an `as::Timer` (AS-TM-033).

- **AS-CM-001** `whenAll(context, Future<Ts>&&...)` returns `Future<std::tuple<Ts...>>`. It becomes ready after all inputs are ready. Element `i` of the tuple is the result of input `i`, regardless of the order in which the inputs became ready.
- **AS-CM-002** The result of `whenAll` is fulfilled on the executor thread of `context`.
- **AS-CM-003** If any input of `whenAll` is broken, the result never becomes ready. It becomes broken once every input is ready or broken, or when `context` stops, so its downstream continuation and captures are released (AS-BK-002).
- **AS-CM-004** `whenAll` and `whenAny` with no futures do not compile. _(compile-fail)_
- **AS-CM-005** `whenAny(context, Future<Ts>&&...)` returns `Future<std::variant<Ts...>>`. When an input becomes ready, the variant holds its result at the index of that input. Results that arrive later are ignored.
- **AS-CM-006** If several inputs of `whenAny` are already ready when it is called, the first of them in argument order wins.
- **AS-CM-007** The promise of `whenAny` is fulfilled exactly once, without atomics: all inner continuations run on the same single-threaded context.
- **AS-CM-008** `makeTimeout(context, ms)` returns `Future<as::Timeout>`, which becomes ready after `ms` on the clock of the executor of `context` (`Executor::now()`). A negative `ms` is truncated to zero.
- **AS-CM-009** `as::Timeout` is an empty tag struct.
- **AS-CM-010** If `context` stops before the timeout expires, the future of `makeTimeout` is broken.
- **AS-CM-011** `expiresIn(context, ms, Future<T>&&)` returns `Future<std::variant<T, as::Timeout>>`: the first of the input result (index 0) and the timeout (index 1) wins, the other is ignored. For `Future<void>`, `T` is `std::monostate`. It behaves as `whenAny(context, future, makeTimeout(context, ms))`, so a broken input yields the timeout (AS-CM-017).
- **AS-CM-012** `whenAll(context, makeTimeout(context, ms), futures...)` becomes ready no earlier than the timeout, and `whenAny(context, makeTimeout(context, ms), futures...)` no later than it (the documented patterns "when all, not earlier than" and "when any, not later than").
- **AS-CM-013** `execute(context, f, args...)` returns `Future<R>`, where `R` is the result type of `f`. It always posts `f(args...)` to the executor of `context` and runs it there, never inline, as `bindDeferred` does (AS-CX-018). The arguments are copied (decayed) into the task.
- **AS-CM-014** If `context` stops before the task of `execute(context, ...)` ran, the task is not invoked, and the returned future is broken.
- **AS-CM-015** `execute(thread, f, args...)` returns `Future<R>`. It posts `f(args...)` to `thread`; the promise is fulfilled on the thread of `thread`. Arguments are copied (decayed) into the task.
- **AS-CM-016** `whenAll`, `whenAny` and `expiresIn` do not accept a nested future (`Future<Future<U>>`) as input; the caller flattens it with `unwrap(context)` first (AS-FP-019). _(compile-fail)_
- **AS-CM-017** A broken input of `whenAny` is ignored. The result becomes broken only when every input is broken, or when `context` stops before an input is ready.

## Executor

- **AS-EX-001** An `Executor` runs the tasks posted to it sequentially, one at a time, all on a single thread.
- **AS-EX-002** `post(task)` accepts the task at any time, from any thread, and returns without running it. The task runs later, in the executor's thread.
- **AS-EX-003** Immediate tasks run in the order in which they were posted.
- **AS-EX-004** `post(delay, task)` runs the task no earlier than `now() + delay`. A negative `delay` is truncated to zero. Tasks with the same due time run in the order in which they were posted.
- **AS-EX-005** `now()` returns a `std::chrono::milliseconds` duration since an unspecified epoch, on the executor's own clock. Clients must not interpret it as system time. Successive calls never return a smaller value.
- **AS-EX-006** `run()` processes tasks until `stop()` is called and returns the exit code. Calling `run()` or `poll()` from inside a task of the same executor is a contract violation.
- **AS-EX-007** `stop()` is equivalent to `stop(0)`. `stop(exitCode)` makes `run()` return `exitCode`, after the task that is currently executing has completed. Stopping an executor that is not running is a no-op.
- **AS-EX-008** Tasks that are queued when `stop()` takes effect, or that are posted while the executor is not running, are kept and run when `run()` or `poll()` processes events again. `stop()` never discards tasks.
- **AS-EX-009** `poll()` processes, without blocking, the tasks that are due at the time of the call, including tasks posted before the call. It returns `true` if it ran at least one task. Delayed tasks that are not yet due are not waited for. For its duration `poll()` counts as running, exactly like `run()`: `isThisThread()` is `true` on the polling thread (AS-EX-014), exceptions reach the exception handler (AS-EX-016), and a throwing handler discards the queue and makes `poll()` re-throw (AS-EX-017). Calling `poll()` or `run()` from inside a task of the same executor is a contract violation.
- **AS-EX-010** All members of `Executor` except `run()` and `poll()` are thread-safe. The methods of a `Timer`, including its destructor, are not members of `Executor`, and this rule does not cover them (AS-TM-028).
- **AS-EX-011** `deleteLater(ptr)` (for `std::shared_ptr&` and `std::unique_ptr&`) sets `ptr` to null at once, and destroys the object it owned from a task posted to this executor, after the current task returns.
- **AS-EX-012** The exception handler is an `Executor::ExceptionHandler` (`MoveOnlyFunction<void(const std::exception_ptr&)>`), so a move-only callable is accepted. It is set with `setExceptionHandler(handler)`, which must be called before `run()` or `poll()`. Calling it while the executor is running is a contract violation.
- **AS-EX-013** The default exception handler re-throws the exception.
- **AS-EX-014** `isThisThread()` returns `true` only while the executor is running, through `run()` or `poll()`, and the caller is the thread that runs it. It returns `false` otherwise, also before `run()`, after `stop()` and after `poll()` returned.
- **AS-EX-015** If the exception handler returns, the task that threw is considered handled, and the executor processes the next task.
- **AS-EX-016** An exception thrown by a task that `run()` or `poll()` runs is logged at level Error under the `ASFT` log context, and then reaches the exception handler, on the executor's thread.
- **AS-EX-017** If the exception handler throws, the executor stops, all posted tasks are discarded, and the `run()` or `poll()` call that ran the task re-throws that exception.
- **AS-EX-018** After AS-EX-017, calling `run()` or `poll()` again restarts the executor with an empty queue; tasks posted afterwards run.
- **AS-EX-019** `EventLoop` and the asio executor log a warning, under the `ASFT` log context, when a task waits in the queue longer than `maxWaitInQueueTime`, or runs longer than `maxTaskExecutionTime`. The thresholds are an immutable `as::SlowTaskLimits{maxWaitInQueueTime, maxTaskExecutionTime}`, given when the executor or its factory is constructed; `Executor` has no setter for them. Both default to 2 seconds, and 0 disables the check. The queue wait of a delayed task counts from its due time, not from the call to `post()`.
- **AS-EX-020** _(withdrawn)_ The executor contract has no timers, I/O watches or Linux signals.
- **AS-EX-021** The executor contract has no I/O watches, and POSIX signals are not part of it either: they belong to the optional interface of AS-PS-002, which an executor may implement. `as::Timer` is part of the contract. [ADR-0008] [ADR-0012]
- **AS-EX-022** `isRunning()` returns `true` only while `run()` or `poll()` is executing, and `false` otherwise. It may be called from any thread (AS-EX-010). `isThisThread()` being `true` implies `isRunning()` being `true`. [ADR-0009]

## Timer

`as::Timer` is the single-owner task bound to one executor. It runs that task once, or again after every interval, on that executor's thread. An _arm_ is the timer's single pending expiry. `firedDue` is the due time of the arm that has just run, on the executor clock (AS-EX-005), not the time at which the task returned. One implementation arms work on the shared task queue of every executor ([ADR-0008](adr/0008-timer-on-the-shared-task-queue.md)).

- **AS-TM-001** `Timer::construct(interval, task)` and `Executor::makeTimer(interval, task)` produce the same kind of timer. `construct(interval, task)` is `Executor::thisThread()->makeTimer(interval, task)`, so the timer is bound to the calling thread's executor. `makeTimer` returns `std::unique_ptr<Timer>` for the executor it was called on. `makeTimer` is a member of `Executor`, so AS-EX-010 covers that call; the `Timer` it returns is bound to the thread that called it.
- **AS-TM-002** The `unique_ptr` returned to the caller is the timer's only owner. A `Timer` is not copyable and not movable: copy and move construction and assignment do not compile. The executor does not destroy the timer, and there is no auto-deleting timer. _(compile-fail)_
- **AS-TM-003** `Timer::Task` is `MoveOnlyFunction<bool()>`, a move-only function of no arguments returning `bool`, so the task can own move-only captures (AS-MF-001) and is not copyable (AS-MF-009). `Timer::Interval` is `std::chrono::milliseconds`.
- **AS-TM-004** Construction does not arm the timer and queues nothing on the executor. `isRunning()` is then false. `interval()` returns the interval that is in force.
- **AS-TM-005** `start()`, called from outside the task on a timer that is not running, arms one expiry at `now() + interval` on the executor clock and makes `isRunning()` true. It does not run the task before `start()` returns. Calling `start()` on the creating thread before the executor is running is valid; a later `run()` or `poll()` runs the task.
- **AS-TM-006** When the task returns, the next arm is due at `firedDue + interval` if the task returns `true` and did not call `stop()`, or if the task called `start()` and the last in-task call to `start()` or `stop()` was `start()`. Otherwise no next arm is armed and the timer is not running. A task that returns `false` and does not end on `start()` therefore runs once. A task that returns `true` and does not end on `stop()` runs again at that due time, so a late loop does not move the cadence to the time the task returned. The due time saturates as AS-TM-011 says. [ADR-0008]
- **AS-TM-007** `setInterval(interval)` and `setTask(task)`, called while the timer is not running, change the interval and replace the task. `interval()` reads back the new interval, and the next `start()` arms that interval. The next run invokes the new task. When `setTask` returns, the previous task has been destroyed and its captures have been released.
- **AS-TM-008** `setInterval` and `setTask` on a running timer report the failure through `as::check` at Error under the library log context (`ASFT`, AS-LG-007) and leave the timer unchanged: the interval in force stays, the armed task stays the one that will run, and a negative interval passed to that call is not stored. The same calls while the timer is not running do not log that Error.
- **AS-TM-009** A negative interval, at construction or at `setInterval` while the timer is not running, becomes zero and is logged at Warn under the library log context (`ASFT`, AS-LG-007). `interval()` then returns zero.
- **AS-TM-010** A zero interval is due on the next turn of the executor: `start()` from outside the task arms `now()`, and does not run the task inline. A repeating timer with a zero interval is due again as soon as the arm has run (`firedDue + interval` is `firedDue`). `run()` keeps invoking it until the task stops the timer or the executor is stopped (AS-TM-022).
- **AS-TM-011** An interval that would overflow the executor clock saturates the same way `post(delay, task)` does. The due time of an out-of-task `start()` is the due time that post would use for `now()` and that interval, and the due time of the next periodic arm is the due time that post would use for `firedDue` and that interval: a sum that does not fit in `std::chrono::milliseconds` becomes the largest representable value, and the arm is not due while `now()` is smaller.
- **AS-TM-012** `stop()` on a running timer, called from outside the task, disarms it: `isRunning()` becomes false, the pending arm does not run, and the executor has nothing queued for that timer, so the loop does not wake for it. `stop()` on a timer that is already stopped does nothing. A second `stop()` inside the same task does nothing.
- **AS-TM-013** `start()` on a timer that is already running, called from outside the task, restarts it from now: the previous arm is dropped and does not run, and one arm is due at `now() + interval`, saturated as AS-TM-011 says. After that call there is a single pending expiry. `isRunning()` stays true.
- **AS-TM-014** A timer has at most one pending arm. `stop()`, destruction, and an out-of-task `start()` on an already running timer drop the previous arm before any new one is armed. Several `stop()` and `start()` calls inside one task do not queue an arm per call; after the task returns, AS-TM-006 leaves either one pending arm or none. Dropping that one not-yet-running arm is internal to the shared task queue. What a caller can observe is that a stopped or destroyed timer does not run, and that a delayed `post` scheduled separately still does. Public `post` stays uncancellable: there is no way to cancel an ordinary `post`. [ADR-0008]
- **AS-TM-015** `remainingTime()` is the time until the pending arm, on the executor clock, so a test-injected clock makes it deterministic. It is zero when the timer is not running. It is clamped at zero when the arm is already due. While the task is executing, the next arm is not yet armed, so `remainingTime()` is zero until the task returns.
- **AS-TM-016** Destroying a timer drops its pending arm, so the task is not invoked, and destroys the task, which releases its captures. After the destructor returns, the executor has nothing queued for that timer. Replacing the task releases the previous captures (AS-TM-007).
- **AS-TM-017** Destroying a timer from inside its own task is a contract violation. It aborts in every build, including when the task has already called `stop()` or `start()`. The abort message identifies destruction from inside the task.
- **AS-TM-018** The task is entered with `isRunning()` true. `stop()` inside the task makes `isRunning()` false before `stop()` returns, so the rest of the task observes the stop. That `stop()` suppresses the next arm even when the task returns `true` (AS-TM-006).
- **AS-TM-019** `start()` inside the task makes `isRunning()` true before `start()` returns, so the rest of the task observes the restart. After the task returns, one arm is due at `firedDue + interval` even when the task returns `false`, provided the last in-task call was `start()` (AS-TM-006). The task is not re-entered immediately: the next run is that arm, on a later turn of the executor, including when the due time is already due.
- **AS-TM-020** The last `start()` or `stop()` inside one task wins (AS-TM-006). Any number of stop/start pairs in that task still leaves a single pending arm, or none, rather than one arm per toggle (AS-TM-014).
- **AS-TM-021** `poll()` runs only arms that were already queued before the call, the same limit AS-EX-009 puts on tasks posted during the poll. A jump of the executor clock past several intervals therefore runs the missed arms in due order, one arm per `poll()`. The next arm is due at `firedDue + interval`; a later `poll()` runs it once the clock is at or past that due time.
- **AS-TM-022** `run()` keeps taking the next arm of a timer that stays armed, until the task returns `false` without ending on `start()`, the task calls `stop()`, or the executor is stopped. `Executor::stop()` does not drop a timer arm and does not make `isRunning()` false; the arm is kept and runs when `run()` or `poll()` processes events again (AS-EX-008).
- **AS-TM-023** A timer arm is a delayed task for ordering. An arm and a delayed `post` that are due at the same time run in the order they were scheduled, the order AS-EX-004 gives tasks with the same due time. Two timers' arms share that order.
- **AS-TM-024** The timer task runs on the executor's thread, ordered with everything else posted there. It is a task of that executor: an exception follows AS-EX-016, and calling `run()` or `poll()` from the task is a contract violation (AS-EX-006, AS-EX-009).
- **AS-TM-025** A timer task that throws is a task exception: it is logged at Error under the `ASFT` log context and passed to the exception handler, on the executor's thread (AS-EX-016). That arm does not reschedule. No next arm is armed, including when the task called `start()` before throwing, and the timer is not running. If the handler returns, the executor continues with the next task (AS-EX-015).
- **AS-TM-026** If the exception handler throws, the executor discards the queue (AS-EX-017). A timer whose arm was pending is left not running, and a later `run()` or `poll()` does not invoke that discarded arm. A timer whose task was the one that threw is left not running as well (AS-TM-025).
- **AS-TM-027** The timer is bound to the thread that created it, and the caller creates it on the thread that drives the executor, so the task and the timer methods run on that thread. The driving thread is the one that calls `run()` or `poll()`, or the worker of a `Thread`. `Timer::construct` uses the calling thread's executor. A timer on a `Thread`'s executor is created on that worker, with `construct` or with `executor()->makeTimer`, and its task runs on the worker. `Thread` has no timer method.
- **AS-TM-028** `start()`, `stop()`, `setInterval()`, `setTask()`, `interval()`, `isRunning()`, `remainingTime()`, and the destructor abort when called from any thread but the one that created the timer. The abort is a contract violation in every build, and the message identifies use from another thread. AS-EX-010 does not cover these methods. Calling them on the creating thread before the executor is running does not abort. [ADR-0008]
- **AS-TM-029** Joining a `Thread` drops a timer arm that has not run, the same way it drops any other delayed task (AS-TH-005), and the join does not wait for the interval. The dropped arm leaves the timer not running: `isRunning()` is false, and the task does not run. The task stays with the timer until the timer is destroyed or the task is replaced. AS-TM-028 still governs who may call `isRunning()`.
- **AS-TM-030** A timer arm that runs participates in the slow-task warnings of AS-EX-019 the same way a delayed task does. Queue wait is measured from the arm's due time, and the task's execution time is measured as for any other task. An arm that is dropped without running does not warn.
- **AS-TM-031** There is one timer implementation, on the shared task queue, for every executor. `EventLoop`, `AsioExecutor`, and `TestExecutor` (AS-TS-002) run this same timer and do not grow a timer of their own, so one suite covers each of them. Asio is not used to arm a timer. Time in these rules is the executor clock of AS-EX-005, including a clock a test supplies, so moving that clock and calling `poll()` is what makes arms due. [ADR-0008]
- **AS-TM-032** `processEvents` runs tasks posted while it is running (AS-TS-003, AS-TS-004), so a step whose clock passes several intervals runs each missed arm in that step, in order. The timer adds no catch-up path of its own. `poll()` still runs one already-queued arm per call (AS-TM-021).
- **AS-TM-033** `makeTimeout` and `expiresIn` stay the future composition of AS-CM-008 and AS-CM-011. They fulfill a future. They are not a Timer. `makeTimeout` posts a delayed task through `Context::post(delay, task)`, so a timeout whose result is ignored (the input of `expiresIn` won) stays queued until it is due or `context` stops.

## Runtime

- **AS-RT-001** `Executor::thisThread()` returns the executor of the calling thread, creating it with the `ExecutorFactory` of the current generation on first use. Repeated calls on one thread, in one generation, return the same executor.
- **AS-RT-002** Different threads get different executors.
- **AS-RT-003** `Runtime::initialize(factory)` starts a generation with `factory`. `Runtime::terminate()` ends it. After `terminate()` and a new `initialize()`, `thisThread()` returns a new executor; executors of an earlier generation are never reused.
- **AS-RT-004** If `initialize()` was not called, the first `thisThread()` starts a generation with the default factory selected by `//executor:default_factory`.
- **AS-RT-005** Calling `initialize()` while a generation is active is a contract violation. Calling `terminate()` when no generation is active is a no-op.
- **AS-RT-006** A factory that returns a null executor makes `thisThread()` a contract violation.
- **AS-RT-007** _(amended)_ `Executor::mainThread()` returns the executor of the main thread of the current generation: the first thread that calls it in that generation, which `Runtime::initialize()` does itself (AS-RT-014). Every later call, from any thread, returns the same executor. If no generation is active, it starts one with the default factory, as `thisThread()` does (AS-RT-013), and binds the caller. It never aborts. [ADR-0012]
- **AS-RT-008** The default factory is `as::AsioExecutorFactory` (standalone asio). `//executor:event_loop` selects the std-only `as::EventLoop` instead. The core target `//:as` includes no asio headers. _(build)_ [ADR-0005]
- **AS-RT-009** Under the test runtime, creating an executor on any thread other than the test thread is a contract violation with a clear message.
- **AS-RT-010** _(withdrawn)_ `ThreadPool` is not part of v1 (AS-TP-001).
- **AS-RT-011** Calling `Runtime::terminate()` while any `Thread` exists (constructed and not yet destroyed) is a contract violation.
- **AS-RT-012** Calling `initialize()` while the generation that `thisThread()` started implicitly (AS-RT-004) is active is a contract violation, as AS-RT-005 says for any active generation. The abort message names the implicit generation as the cause.
- **AS-RT-013** After `terminate()`, a `thisThread()` without a new `initialize()` starts a new generation with the default factory, as AS-RT-004 does on first use, and returns a new executor.

## Thread

- **AS-TH-001** `Thread(name = std::nullopt)` starts a thread and returns only after the thread has created its executor through the runtime factory. `executor()` is non-null from then on.
- **AS-TH-002** `post(task)` and `post(delay, task)` run on the thread, in the order posted, and are thread-safe. Delay rules are those of AS-EX-004.
- **AS-TH-003** Inside the thread, `Executor::thisThread()` returns `executor()`.
- **AS-TH-004** A name longer than 15 characters (bytes) is cut to 15. `name()` returns the cut name, or an empty string when none was given. When a name was given, the operating-system thread name is set from inside the new thread, and equals the cut name; an unnamed `Thread` keeps the name the operating system gives it.
- **AS-TH-005** `join(onJoined)` is asynchronous. It first runs the immediate tasks that are already queued, drops the delayed tasks that are still pending, stops the executor, joins the thread, and then invokes `onJoined` on the executor of the thread that called `join`. The dropped delayed tasks and their captures are destroyed before the thread ends, for the executors of this library; an executor from a custom factory may keep them until it is destroyed.
- **AS-TH-006** `syncJoin()` does the same as `join()` but blocks until the thread is joined.
- **AS-TH-007** All members except `post` and `executor()` must be called from the thread that created the `Thread`. Any other call is a contract violation.
- **AS-TH-008** Destroying a `Thread` that was not joined aborts.
- **AS-TH-009** `post` after `join`/`syncJoin` was called, and calling `join`/`syncJoin` a second time, are contract violations.
- **AS-TH-010** If an exception escapes the executor of a `Thread`, it is logged and `std::terminate()` is called.
- **AS-TH-011** `Thread` is not copyable. It is not an `Executor`, but a `Context` can be bound to `executor()`. _(compile-fail)_
- **AS-TH-012** Posting directly to `executor()` of a `Thread` that was joined is accepted and does not abort (unlike `Thread::post`, AS-TH-009). The `Thread` does not run those tasks; they and their captures are destroyed with the executor.

## ThreadPool _(withdrawn)_

`ThreadPool` is not part of this version. A pool would be the only place where the library runs user callables in parallel with each other. Work is offloaded with `execute(thread, f, args...)` (AS-CM-015) on one or more `Thread`s, each of which runs its tasks in order. A pool can be added later without breaking this version.

- **AS-TP-001** _(withdrawn)_ `ThreadPool` is not part of v1.
- **AS-TP-002** _(withdrawn)_ See AS-TP-001.
- **AS-TP-003** _(withdrawn)_ See AS-TP-001.
- **AS-TP-004** _(withdrawn)_ See AS-TP-001.
- **AS-TP-005** _(withdrawn)_ See AS-TP-001.
- **AS-TP-006** _(withdrawn)_ See AS-TP-001.
- **AS-TP-007** _(withdrawn)_ See AS-TP-001.

## Testing library

`//testing` is `testonly`. It is this library's test support.

- **AS-TS-001** The fixture `as::testing::Test` initializes the test runtime in `SetUp()` and terminates it in `TearDown()`, so every test starts with a fresh `TestExecutor`.
- **AS-TS-002** The test runtime provides exactly one executor, the `TestExecutor` of the test thread. Its clock is virtual: `now()` changes only when `processEvents()` advances it.
- **AS-TS-003** `processEvents()` runs all tasks posted to the executor, including the ones those tasks post in turn, and returns when no task is due. It does not run delayed tasks that are not yet due. It returns the number of tasks it ran.
- **AS-TS-004** `processEvents(timerStep)` advances the virtual time by `timerStep` and runs all tasks that become due on the way, including newly posted ones. The virtual time is set to the due time of each delayed task while it runs, so a task posted from it with a delay is due relative to that time, and the time equals the end of the step when the call returns. Example: `post(10ms, [] { post(5ms, f); }); processEvents(18ms);` runs the outer task at 10 ms, `f` at 15 ms, and returns at 18 ms.
- **AS-TS-005** `processEvents(stopPredicate)` and `processEvents(timerStep, stopPredicate)` additionally evaluate the predicate before each task and return as soon as it is true. `stopProcessEvents()` makes a running `processEvents()` return after the current task.
- **AS-TS-006** `TestPromise<T>` wraps a `Promise<T>`. `future()` returns its future, `fulfill(value)` fulfills it (no argument for `T = void`), `isRequested()` is `true` after `future()` was called, and `isCompleted()` is `true` after both `future()` and `fulfill()` were called.
- **AS-TS-007** `ReturnFuture(testPromise)` is a gmock action that returns the future of the `TestPromise`.
- **AS-TS-008** `MoveTracer` is move-only and counts how often it was moved; `CopyTracer` is copyable and counts copies and moves. The counts are shared by all objects that originate from one initially created tracer. Each tracer has a unique sequence number and an optional user value, and construction, copy, move and destruction are logged.
- **AS-TS-009** `//testing` has no `waitFor` or other real-time blocking helper. [ADR-0004]
- **AS-RT-014** `Runtime::initialize(factory)` makes the calling thread the main thread of the new generation, so `mainThread()` called on that thread returns the same object as `thisThread()`. In a generation that started implicitly (AS-RT-004), no thread is bound until the first call of `mainThread()`: a worker thread that calls it first becomes the main thread. `Runtime::terminate()` ends the binding with the generation, and executors of an earlier generation are never returned (AS-RT-003). [ADR-0012]
- **AS-RT-015** `mainThread()` may be called from any thread. Under the test runtime (AS-RT-009) it returns the executor of the test thread and creates none on another thread.

## POSIX signals

POSIX signals are an optional capability of an executor, in `//:as` as a header and in the asio adapter as an implementation ([ADR-0012](adr/0012-application-facade-and-posix-signals.md)). A POSIX signal is the operating-system mechanism, not an `as::Signal`.

- **AS-PS-001** `as::PosixSignal` is an enum class with the values `Interrupt` (SIGINT) and `Terminate` (SIGTERM). No other POSIX signal is supported.
- **AS-PS-002** `as::SignalCapable` is an interface with `setSignalHandlers(handlers)`, where `handlers` maps a `PosixSignal` to a `std::function<void(PosixSignal)>`. An executor that supports it derives from `SignalCapable` besides `Executor`. `AsioExecutor` supports it. `EventLoop` and `TestExecutor` do not.
- **AS-PS-003** A handler runs as a task on the executor's thread, in the order the POSIX signals arrived, and never in the context of the signal itself. A POSIX signal that arrives while the executor is not running is delivered when it runs again.
- **AS-PS-004** `setSignalHandlers` replaces all handlers set before. A signal that had a handler and is not in the new map goes back to the disposition the process had before its handler was set. An empty map therefore removes all handlers. A signal that never had a handler is not touched.
- **AS-PS-005** `setSignalHandlers` may be called before `run()`, or from a task of the executor. Calling it from another thread while the executor is running is a contract violation.
- **AS-PS-006** A POSIX signal without a handler keeps its default disposition.

## Signal

`Signal`, `Subscription` and `Attribute` are in `//:signal` ([ADR-0011](adr/0011-signals-are-in-scope-with-lazy-pruning.md)), not in `//:as`. A signal is notified many times, in contrast to a promise (AS-FP-001). "Subscriber" is the callable attached with `subscribe`; it is not a continuation. `when()`, `subscribe(executor, f)` and `connect()` are post-v1.

- **AS-SG-001** `Signal<Args...>` notifies its subscribers with arguments of types `Args...`, which are passed to every subscriber as const lvalues. `Signal<>` has no arguments. A signal argument written `const T&` behaves as `T`.
- **AS-SG-002** `Signal` is neither copyable nor movable. _(compile-fail)_
- **AS-SG-003** `notify(args...)` invokes every active subscriber once, in the order the subscriptions were made, and returns `void`. It is `noexcept`.
- **AS-SG-004** `notify` works on a snapshot of the subscribers taken when it starts. A subscriber added during the notification is not invoked by it. A subscriber whose subscription ended before the snapshot is not invoked.
- **AS-SG-005** No lock is held while a subscriber runs, and none is held while a subscriber or its captures are destroyed. A subscriber may call `subscribe`, `notify` (recursively), `next` or `Subscription::reset` on the same signal, and may destroy the signal it was notified from.
- **AS-SG-006** `subscribe(f)` returns a `[[nodiscard]] Subscription` for a synchronous subscriber. `f` runs inline on the thread that calls `notify`. `f` must be invocable with `Args...`, otherwise the call does not compile. _(compile-fail)_
- **AS-SG-007** `subscribe(context, f)` returns `void` and creates a contextual subscriber: every notification posts `f` to the context's executor, also when `notify` runs on that executor's thread (as `bindDeferred`, AS-CX-018). `f` receives decayed copies of the arguments as lvalues. `f` must be invocable with `Args...`, otherwise the call does not compile. _(compile-fail)_
- **AS-SG-008** A contextual subscriber is not invoked after its context stopped, and its captures were released at the stop (AS-CX-015). A notification posted before the stop and not yet run is discarded (AS-CX-015, AS-CX-019). Notifying the signal afterwards posts nothing for it.
- **AS-SG-009** Destroying a signal ends all its subscriptions, with one exception: a notification already posted to a live context is still delivered. A `Subscription` of a destroyed signal is valid and inert.
- **AS-SG-010** The entry of a stopped context is removed from the signal at the next `notify` or `subscribe`. Until then it holds no captures and posts nothing. This is not observable except through AS-SG-008. [ADR-0011]
- **AS-SG-011** `next()` returns a `[[nodiscard]] Future<R>` that becomes ready with the arguments of the first notification that starts after the call. `R` is `void` for `Signal<>`, `T` for `Signal<T>`, and `std::tuple<Args...>` (decayed) for two or more arguments. Several futures from `next()` become ready by the same notification. `next()` does not replay.
- **AS-SG-012** If the signal is destroyed before the notification, the future of `next()` is broken (AS-BK-001). A future that is dropped or has no continuation does not affect the signal.
- **AS-SG-013** If a synchronous subscriber throws, the process terminates, because `notify` is `noexcept`. If a contextual subscriber throws, the exception reaches the executor's exception handler (AS-CX-030, AS-EX-016).
- **AS-SG-014** `subscribe`, `next` and `notify` may be called from any thread, also concurrently. Destroying a signal while another thread is inside one of its members is a contract violation that is not detected.

## Subscription

- **AS-SB-001** `Subscription` is default-constructible (empty), move-only, and a moved-from subscription is empty. `explicit operator bool` is `true` while the subscription is held, and `false` when empty or after `reset()`.
- **AS-SB-002** Destroying a subscription or calling `reset()` ends it: the subscriber is not started again after the call returns, from any thread. An invocation counts as started at the check that immediately precedes the call (AS-SB-003). Ignoring the result of `subscribe(f)` ends the subscription at once.
- **AS-SB-003** `reset()` and the destructor do not wait for an invocation that is running on another thread. That invocation completes, and the subscriber and its captures are destroyed when the running notification is done with it, on that thread. A notification that has not reached the subscriber yet skips it and releases it then. When no notification holds the subscriber, it is destroyed in the call. [ADR-0006] [ADR-0004]
- **AS-SB-004** A subscriber may reset or destroy its own subscription. The running call completes first (AS-SB-003).
- **AS-SB-005** `reset()` on an empty subscription is a no-op. `reset()` and the destructor may run on any thread. Concurrent calls on the same `Subscription` object are a contract violation that is not detected.

## Attribute

- **AS-AB-001** `Attribute<T>` holds a `T` and a signal `changed` of type `Signal<T>`, which is a public member. `T` must be copy-constructible and `std::equality_comparable`, otherwise the type does not compile. _(compile-fail)_
- **AS-AB-002** `Attribute` is neither copyable nor movable. It has a default constructor when `T` is default-initializable, and a constructor that takes the initial value. _(compile-fail)_
- **AS-AB-003** `value()` returns a copy of the current value, from any thread.
- **AS-AB-004** `set(v)` does nothing when `v == value()`. Otherwise it stores `v` and notifies `changed` with `v`. It may be called from any thread.
- **AS-AB-005** `subscribe(f)` calls `f` once inline with the current value before it returns, then on every change as a synchronous subscriber (AS-SG-006). It returns a `[[nodiscard]] Subscription`.
- **AS-AB-006** `subscribe(context, f)` posts the current value to the context first, then every change, in order, as a contextual subscriber (AS-SG-007).
- **AS-AB-007** A subscriber of `subscribe` receives the value at the time of subscribing, and then every later change: none is lost and none is delivered twice, also when `set` runs on another thread. Subscribing through `changed.subscribe(...)` does not replay.
- **AS-AB-008** Order is guaranteed for contextual subscribers and for a single thread calling `set`. When several threads call `set` concurrently, or `set` races a synchronous `subscribe`, a notification may reach a subscriber before an older one (including before the replay).
- **AS-AB-009** No attribute lock is held while a subscriber runs or is destroyed. The lock order is attribute mutex, then signal mutex.

## Options

`as::Options` is in `//app`. Its public header includes no Boost header (AS-OP-006). The command line is parsed with Boost.Program_options.

- **AS-OP-001** `add<T>(name, help)` declares an option. `T` is one of `bool`, `int`, `std::int64_t`, `double`, `std::string` and `std::vector<std::string>`. Any other `T` does not compile. _(compile-fail)_
- **AS-OP-002** `name` has the form `"long"` or `"long,s"` with one short letter. A `bool` option is a flag and takes no value. A `std::vector<std::string>` option takes one or more values and may be repeated.
- **AS-OP-003** Declaring a name twice, a name that a built-in option uses (AS-AP-006 to AS-AP-008), a name that is not of the form of AS-OP-002, or a short letter that another option already uses, is a contract violation. Declaring after `Application::run()` started is a contract violation.
- **AS-OP-004** `isSpecified(name)` is `true` only if the option was on the command line. A name that was never declared gives `false`.
- **AS-OP-005** `value<T>(name)` returns `Expected<T, OptionError>`. The error is `NotDeclared`, `NotSpecified` or `WrongType` (when `T` is not the declared type). `value<T>(name, fallback)` returns `fallback` instead of any of these errors. Neither function throws.
- **AS-OP-006** No public header of `//app` includes a Boost header, so a user of the target needs no Boost include path. _(build)_

## Application

`as::Application` is in `//app`, not in `//:as` ([ADR-0012](adr/0012-application-facade-and-posix-signals.md)). The core does not depend on it. "Stop" in this section is the stop of the application, not the stop of a context.

- **AS-AP-001** `Application(argc, const char** argv)` is neither copyable nor movable. `argv` must stay valid for the lifetime of the object.
- **AS-AP-002** `setDescription(text)`, `setVersion(text)`, `setStopTimeout(duration)` and `options()` configure the application, and are only allowed before `run()`. Calling one afterwards is a contract violation.
- **AS-AP-003** `onStart(f)` and `onStop(f)` set the two steps. `f` for `onStart` is invocable with `const Options&` and returns `Future<void>`. `f` for `onStop` is invocable without arguments and returns `Future<void>`. Each may be set once; a second call is a contract violation.
- **AS-AP-004** `run()` returns the exit code. Without an `onStart`, `run()` still starts the runtime, then logs an error and returns `ExitCode::Failure` without calling `onStop`.
- **AS-AP-005** `run()` does, in this order: parses the command line (AS-AP-006 to AS-AP-009), checking a parse error, then `--help`, then `--version`, then the log level, so `--help --bogus` fails and `--help` with an invalid `AS_LOG_LEVEL` still prints the help; starts a runtime generation with the default factory, which is a contract violation if one is already active (AS-RT-005, AS-RT-012); makes the calling thread the main thread through `Runtime::initialize()` (AS-RT-014); installs the termination handlers if the executor supports it (AS-AP-014, AS-AP-015); posts `onStart`; runs the executor. After the executor stops it removes the handlers, ends the runtime generation, and returns. It blocks until then. A second call of `run()` on the same object is a contract violation, including after `--help`, `--version` or a command-line error.
- **AS-AP-006** `--help` and `-h` print the usage and the options to stdout, and `run()` returns `ExitCode::Success`. No runtime is started and `onStart` is not called.
- **AS-AP-007** `--version` and `-v` print the text set by `setVersion`, and `run()` returns `ExitCode::Success`. No runtime is started.
- **AS-AP-008** `--log-level` takes `verbose`, `debug`, `info`, `warn`, `error` or `fatal` (case-insensitive) and sets the level of `as::log::defaultContext()`. The environment variable `AS_LOG_LEVEL` takes precedence over the option. An empty `AS_LOG_LEVEL` counts as unset. An invalid value from either source fails even when the other is valid: it prints a message to stderr and `run()` returns `ExitCode::Failure`.
- **AS-AP-009** A command line that does not parse (unknown option, missing or malformed value) prints the message and the usage to stderr, and `run()` returns `ExitCode::Failure`. No runtime is started.
- **AS-AP-010** `stop(exitCode)` may be called from any thread. The first call starts the stop; every later call, from any source, has no effect and is logged at Info, and the exit code of the first call wins. `stop()` before `run()` is a contract violation. After `run()` has returned, `stop()` logs at Info and returns.
- **AS-AP-011** A stop calls `onStop` once, on the main thread. When its future is ready, the executor stops with the exit code. If `onStop` was not set, the executor stops at once. If the future of `onStop` is broken, the application logs an error and stops the executor with the exit code of the stop.
- **AS-AP-012** A stop requested before the future of `onStart` is ready is held. `onStop` is called when that future is ready, or broken. `onStart` is never interrupted.
- **AS-AP-013** If the future of `onStart` is broken, the application logs an error, runs `onStop` as for a stop, and `run()` returns `ExitCode::Failure` unless a stop with another exit code was requested first.
- **AS-AP-014** A termination request, which is a `PosixSignal` `Interrupt` or `Terminate`, calls `stop(ExitCode::Success)` on the main thread and logs the request at Info.
- **AS-AP-015** If the main-thread executor is not `SignalCapable`, `run()` installs no handler, logs a warning, and continues.
- **AS-AP-016** If a stop timeout is set (AS-AP-002) and the future of `onStop` is not ready within it, the executor stops and `run()` returns `ExitCode::StopTimeout`. Pending work is dropped as by a context stop. The timeout starts when `onStop` is called. A future that becomes ready after the timeout has expired is ignored. Without a timeout the wait is unlimited. A stop timeout of zero means no timeout (the wait stays unlimited), the same 0-disables convention as AS-EX-019.
- **AS-AP-017** `context()` returns a `Context` on the main-thread executor. It is valid from the moment `run()` has started the runtime generation until `run()` returns. Calling it at any other time is a contract violation.
- **AS-AP-018** `ExitCode` has the constants `Success` (0), `Failure` (1) and `StopTimeout` (124).
- **AS-AP-019** A task that throws on the main thread reaches the executor's exception handler (AS-EX-012, AS-EX-016). `run()` does not catch it.

## Appendix A: why these choices were made

These rows record choices that keep the behaviour defined. The rule text above is the contract. This table says why the choice was made.

| Rule | Decision | Why |
|---|---|---|
| AS-AT-008 | Message is flushed to the sink before the process terminates | Otherwise the cause of an abort can be lost |
| AS-MF-002/003/005/008 | Empty state, invoking empty aborts, move never throws, inline storage of up to three pointers | Not otherwise specified |
| AS-ER-003/006 | `value()`/`error()` on the wrong state aborts instead of throwing; equality | "The library never throws" |
| AS-LG-003/012 | A log call picks its context by an explicit first argument; calls without one use the `DFLT` context | A qualified call such as `as::log::info(...)` cannot see a context declared in the caller's scope, so a macro in that scope cannot choose the context. The context is an explicit first argument. Calls without one use the `DFLT` context. |
| AS-LG-013/014 | Default filter level Info; `setSink(nullptr)` restores the default sink | Not otherwise specified |
| AS-LG-015 | `Sink::flush()` and `as::log::flush()` | AS-AT-008 needs a way to flush the active sink |
| AS-LG-006/008 | `setSink()` thread-safety; Fatal does not abort | Keeps `assertThat` the only abort path |
| AS-FP-011/015 | Value is moved into `f`; same-context order follows fulfilment order | Needed for move-only results and for deterministic tests |
| AS-BK-007 | Attaching to a broken state releases the callable at once | Avoids leaking captures |
| AS-WO-005 | Return type of `whenOk` when `f` returns a future | AS-WO-004 states the allowed return types, not the result type |
| AS-CX-017 | Destroying all wrapper copies does not cancel queued calls | Queued calls keep the shared slot alive. A weak reference would drop a fire-and-forget callback once every wrapper copy is gone. |
| AS-CX-025/026/027 | `reset()`/`~Context()` abort off the executor thread while it runs and from inside the context's own callables; the new state is installed before the old one stops | Teardown runs on the executor thread, and a callable is never destroyed while it runs. `reset()` and `~Context()` abort off that thread while the executor runs, and they abort from inside the context's own callables. The new state is installed before the old one stops. |
| AS-EX-022 | `Executor::isRunning()` | `isThisThread()` cannot tell "wrong thread" from "executor not running", which AS-CX-025 needs |
| AS-BK-015/016 | A downstream continuation of another context is released on its own executor; `map` captures die on the breaking thread | Keeps the affinity guarantee of ADR-0009 across contexts; `map` has no context to hand the release to |
| AS-CX-011 | A callable that returns `Future<U>` gives `Future<std::optional<U>>`, not `Future<std::optional<Future<U>>>` | A callable that returns `Future<U>` gives `Future<std::optional<U>>`. A nested future could not be used by the caller of the callback. |
| AS-CX-030 | A throwing `bind`/`bindDeferred` callable propagates to the caller (inline) or to the executor's exception handler (posted) | Mirrors AS-BK-004. Inline there is no returned future to be broken, because the exception leaves the call |
| AS-CX-031 | Posted `bind` calls store decayed argument copies and pass them as lvalues | Generic lambdas have no fixed parameters; the posted call outlives the caller's arguments |
| AS-CX-018 | `bindDeferred` wrapper returns `void` | A posted call cannot return the result |
| AS-CX-020/021 | `onStop(f)` returns `void` and the context owns the handlers; no `StopCallback` | Minimal first version (ADR-0010). Costs a per-context handler list and cancellation of a handler |
| AS-CM-003/004/006/010 | Behaviour for broken inputs, empty argument lists, ties, and a stopping context | Not otherwise specified |
| AS-CM-003/017 | `whenAll` is broken once every input is ready or broken; `whenAny` only when every input is broken | A result that stayed pending would hold the downstream captures until the context stops. `whenAll` is broken once every input is ready or broken. `whenAny` is broken only when every input is broken. |
| AS-CM-016 | Nested futures are rejected as composition inputs | AS-FP-018 flattens inside `then`, so a nested future as a composition input would make the result type ambiguous. `map()` rejects nested futures for the same reason. |
| AS-EX-003/004/005 | FIFO order for equal due times; monotonic `now()`; `now()` is `std::chrono::milliseconds` since an unspecified epoch | Needed for deterministic ordering. `now()` is `std::chrono::milliseconds` since an unspecified epoch, rather than a typed time point. |
| AS-EX-008 | `stop()` keeps queued tasks | `stop()` keeps queued tasks. |
| AS-EX-006/009/010/014/016/017 | `poll()` counts as running (`isThisThread()`, exception handler, discard and re-throw); a nested `run()`/`poll()` from a task of the same executor aborts; `poll()` is not thread-safe; the exception is logged at Error under `ASFT` before the handler runs | `poll()` counts as running, the same way `run()` does: `isThisThread()`, the exception handler, discard and re-throw. A nested `run()` or `poll()` from a task of the same executor aborts. `poll()` is not thread-safe. The exception is logged at Error under `ASFT` before the handler runs. |
| AS-EX-012 | `setExceptionHandler` while running aborts; the handler type is `MoveOnlyFunction<void(const std::exception_ptr&)>` | The handler is installed before `run()`. Its type is `MoveOnlyFunction<void(const std::exception_ptr&)>`. |
| AS-EX-014 | `isThisThread()` is `false` while not running | `isThisThread()` is `false` while the executor is not running. |
| AS-EX-019 | Thresholds are an immutable `SlowTaskLimits` set at construction; a delayed task waits from its due time | Thresholds are an immutable `SlowTaskLimits` set at construction, so they stay race-free. A delayed task waits from its due time. Counting from the post would warn for every long delay. |
| AS-RT-005 | `initialize()` twice aborts; `terminate()` without a generation is a no-op | Not otherwise specified |
| AS-RT-011/012/013 | `terminate()` while a `Thread` exists aborts; `initialize()` after an implicit generation aborts with a message naming that cause; after `terminate()`, `thisThread()` starts a new default generation | `terminate()` while a `Thread` exists aborts. `initialize()` after an implicit generation aborts with a message naming that cause. After `terminate()`, `thisThread()` starts a new default generation. A live thread would keep an executor of the ended generation running. |
| AS-TH-012 | Posting to the executor of a joined `Thread` is accepted; the tasks are destroyed with the executor | Posting to the executor of a joined `Thread` is accepted. The tasks are destroyed with the executor. `post` on an `Executor` does not abort, and only `Thread::post` knows about the join. |
| AS-TH-005 | Delayed tasks dropped by a join are destroyed at the join, not with the executor | Delayed tasks dropped by a join are destroyed at the join, not with the executor. Executors are shared, so waiting for the executor's destruction could keep captures, and the objects owning the `Thread`, alive. `Thread` does this through a private hook of `Executor`. |
| AS-TH-004 | The 15-character cut counts bytes; an unnamed `Thread` does not touch the operating-system thread name | The 15-character cut counts bytes. An unnamed `Thread` does not touch the operating-system thread name. The Linux limit is 16 bytes including the terminator, and clearing the inherited name would hide the thread in `ps` and `top`. |
| AS-TS-005 | Predicate evaluation points; `stopProcessEvents()` | Doxygen documents the overloads, not the evaluation point |
| AS-TM-015 | While the task is executing, `remainingTime()` is zero | While the task is executing, `remainingTime()` is zero. The next arm is armed only after the task returns, so there is no pending expiry during the task. Remaining time is defined for a pending arm, and is zero when the timer is not running. |
| AS-SG-002/014 | `Signal` is not movable, and destroying it while another thread is inside a member is a contract violation | `Signal` is not movable. Destroying it while another thread is inside a member is a contract violation. A deleted move leaves no moved-from state. |
| AS-SG-004/005 | Snapshot semantics for `notify`, no lock around user code, and a subscriber may destroy its signal | `notify` snapshots the subscribers, takes no lock around user code, and a subscriber may destroy its signal. |
| AS-SG-010 | Stopped contexts are pruned lazily | No registry or hook in `Context` (ADR-0011) |
| AS-SG-011/012 | `next()` yields `T` for one argument and a tuple only for two or more; it is broken when the signal dies first | `next()` yields `T` for one argument and a tuple only for two or more. It is broken when the signal dies first. A one-argument signal does not wrap the value in a tuple. |
| AS-SB-003/004 | `reset()` does not wait for a running invocation | A wait would block (ADR-0004). Same trade-off as ADR-0006 |
| AS-AB-003 | `value()` returns a copy | The value is behind a mutex, so there is no `std::atomic` trait and no reference to hand out |
| AS-AB-007/008/009 | Replay is bound and read under the attribute lock; contextual replay is posted under it; order across racing threads is not guaranteed | Replay is bound and read under the attribute lock, so a racing change is not lost. Contextual replay is posted under that lock. Order across racing threads is not guaranteed. Contextual order is. |
