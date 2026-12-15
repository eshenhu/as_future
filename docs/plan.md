# as_future

`as_future` is a clean-room, MIT-licensed C++20 library in namespace `as`. It is a non-blocking Future/Promise plus a Context/Executor model for event-loop programs.

Observable behaviour is [spec.md](spec.md). The lifetime of a continuation is [lifetime.md](lifetime.md). Recorded decisions are [adr/](adr/). Vocabulary is [GLOSSARY.md](../GLOSSARY.md). Contributor rules are [instruction.md](../instruction.md).

## What it is

A promise is fulfilled once. The future is the caller's handle. A continuation runs on a context, and that context owns one executor. An executor runs one posted task at a time.

The library is built around cooperative cancellation (`std::stop_source` and `std::stop_callback`, both internal), a pluggable log facade (spdlog by default), a pluggable default executor (standalone asio by default), Bazel with Bzlmod, and a Linux and macOS CI matrix.

## Non-goals

- No blocking API: no `get()`, `wait()`, or `waitFor()`.
- Futures do not carry exceptions. Expected failures are values (`as::Expected`).
- The executor contract has no I/O watches. POSIX signals are the optional `SignalCapable` interface, implemented only by `as::AsioExecutor`.
- No Windows or MSVC support.
- No `ThreadPool`. Offload work with `execute(thread, f, args...)` on one or more `as::Thread` values. Each thread runs its tasks in order.
- No public `std::stop_token`. `Context::onStop(f)` is the only public cancellation hook. There is no abandonment signal.
- `//:signal` and `//app:application` are optional. The core never depends on them. No Boost header is public.

## Modules

| Target | What it is |
|---|---|
| `//:as` | Core: Future, Promise, Context, Executor, Timer, Runtime, Thread, Expected, MoveOnlyFunction, `whenAll`, `whenAny`, `execute` |
| `//log:api` | Log facade. Backends: `//log:spdlog` (default), `//log:stderr`, `//log:null` |
| `//adapters/asio:asio_executor` | `as::AsioExecutor`, the default executor |
| `//adapters/asio:factory` | Factory for `as::AsioExecutor` |
| `//executor:event_loop` | Std-only factory |
| `//:signal` | `as::Signal`, `as::Subscription`, `as::Attribute` |
| `//app:application` | `as::Application` |
| `//app:options` | `as::Options` |
| `//testing:testing` | Test-only runtime, fixture, `TestPromise`, `ReturnFuture`, tracers |

`label_flag //log:backend` defaults to `//log:spdlog`. `label_flag //executor:default_factory` defaults to `//adapters/asio:factory`.

## Ownership and cancellation

```mermaid
classDiagram
direction LR
class Promise {
  -shared_ptr SharedState
  +fulfill(value)
  +operator()(value)
  +future()
}
class Future {
  -shared_ptr SharedState
  +then(context, f)
  +map(f)
  +whenOk(context, f)
  +unwrap(context)
}
class SharedState {
  -mutex
  -optional value
  -unique_ptr Continuation
  -bool futureTaken
}
class Continuation {
  -optional callable
  -Executor owner
  -Promise output
  -stop_callback onContextStop
}
class Context {
  <<noncopyable>>
  -shared_ptr ContextState
  +post(task)
  +post(delay, task)
  +bind(f)
  +bindDeferred(f)
  +onStop(f)
  +reset()
  +isThisThread()
}
class ContextState {
  -shared_ptr Executor
  -stop_source stop
  -int callbackDepth
}
class Executor {
  +thisThread()$
  +post(task)
  +post(delay, task)
  +run()
  +stop()
  +poll()
  +now()
  +deleteLater(ptr)
  +setExceptionHandler(h)
  +isThisThread()
  +makeTimer(interval, task)
}
class Timer {
  <<noncopyable>>
  +construct(interval, task)$
  +start()
  +stop()
  +isRunning()
  +remainingTime()
}
class Runtime {
  +initialize(factory)$
  +terminate()$
}
class ExecutorFactory {
  +makeExecutor()
}
class Thread {
  <<noncopyable>>
  +post(task)
  +executor()
  +join(onJoined)
  +syncJoin()
}
Promise --> SharedState : strong
Future --> SharedState : strong
SharedState *-- Continuation : owns while pending
Continuation ..> ContextState : stop_token only
Context --> ContextState : strong
ContextState --> Executor : strong
Runtime --> ExecutorFactory : current generation
ExecutorFactory ..> Executor : creates for thisThread
Thread --> Executor : owns its thread executor
Executor --> Timer : makeTimer
```

A continuation or bound callable lives in a slot, a plain `std::optional`. `retire()` and `runNow()` run on the executor thread while the executor is running, so they are serialized.

- The executor path moves a one-shot continuation out of its slot, invokes it, and fulfills the output promise. A multi-shot `bind` callable stays in the slot.
- The stop callback empties the slot. That destroys the callable and, for a continuation, the output promise. The output state becomes broken, and downstream continuations are released. A downstream continuation of another context is released from a task posted to its own executor (AS-BK-015).
- A callable is never destroyed while it runs. `reset()` and `~Context()` called from a callable of the same context abort (`ContextState::callbackDepth`, AS-CX-026).
- If the callable throws, the output promise is destroyed unfulfilled, and the exception continues to the executor's exception handler.
- The stop callback never takes the shared-state mutex of the state that holds the continuation.
- A `stop_callback` is never destroyed while any mutex is held.
- On delivery, the value and the continuation are moved out under the lock, then accepted or posted after the unlock.
- `Context::reset()` installs a fresh `ContextState` on the same executor, then calls `request_stop()` on the old one. The destructor calls `request_stop()`. Both run on the executor thread, or inline while the executor is not running, and abort otherwise ([ADR-0009](adr/0009-context-reset-runs-on-the-executor-thread.md)). `reset()` is not thread-safe: no other member of the same context runs while it executes.
- Wrappers from `bind` and `bindDeferred`, and tasks from `Context::post`, are a callable plus a stop callback. The context has no registry of them. The one exception is the `onStop` handler list ([ADR-0010](adr/0010-onstop-is-owned-by-the-context.md)). Queued wrapper calls keep the shared callable slot alive, and a stop empties it.
- A stop never overlaps a running callback of the same context ([ADR-0006](adr/0006-context-stop-does-not-wait-for-running-callbacks.md), [ADR-0009](adr/0009-context-reset-runs-on-the-executor-thread.md)).

The narrative for the same rules is [lifetime.md](lifetime.md).

## Exception handling

- The library never initiates exceptions. Public functions are `noexcept` wherever that is true.
- Client code may throw. `as::MoveOnlyFunction` gives the strong exception guarantee.
- Each executor has an exception handler, invoked when an exception reaches its event loop. Clients install one with `setExceptionHandler()`.
- Executors driven by `run()` or `poll()` (the asio executor, `EventLoop`, and `TestExecutor`): the exception is logged at Error under `ASFT`, then passed to the handler. The default handler rethrows. If the handler returns, the event is handled and the loop continues. If the handler throws, the loop stops, posted events are discarded, and the exception is rethrown from the `run()` or `poll()` that ran the task. `run()` can start the executor again.
- `as::Thread` runs its executor internally. If `run()` throws on that thread, the exception is logged and `std::terminate()` is called.
- An inline `map()` callback must be invocable as `noexcept`. A throw is rejected at compile time.

## Repository layout

```
as_future/
  MODULE.bazel  .bazelrc  .bazelversion  BUILD.bazel
  LICENSE (MIT)  README.md  CHANGELOG.md  AGENTS.md  instruction.md  GLOSSARY.md
  .clang-format  .clang-tidy  .clangd  .github/workflows/{ci,lint,docs,release}.yml
  bazel/copts.bzl
  include/as/                # public core headers
  include/as/detail/         # private headers
  src/
  executor/                  # label_flag default_factory, event_loop factory
  log/                       # facade, backends, label_flag backend
  adapters/asio/include/as/adapters/  # asio_executor.h
  testing/include/as/testing/         # test-only headers
  test/{unit,stress,compile_fail}/
  benchmark/  examples/
  docs/                      # plan.md, spec.md, lifetime.md, adr/
```

Build configs in `.bazelrc`: `asan`, `tsan`, `ubsan`, `clang-tidy`, `ci`, `opt`. `bazel/copts.bzl` holds the warning and hardening flags as a `select()` on the compiler. Warnings are errors under `--config=ci`. BCR dependencies: googletest, catch2, spdlog, asio (standalone), `rules_cc`, `platforms`.

## Not in this version

These can be added later without breaking the current API: `Signal::when`, `Attribute::when`, `subscribe(executor, f)`, `Signal::connect`, and `ThreadPool`.
