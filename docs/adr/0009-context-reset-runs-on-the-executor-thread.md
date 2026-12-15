# Context reset and teardown run on the context's executor thread

Status: **Accepted**. Reflected in `docs/spec.md` and `docs/plan.md`. Amends ADR-0002 and ADR-0006.

## Context

A `Context` is a thread-affinity tool. The owner of a context, and everything its callbacks capture, is touched on the context's executor thread, so it needs no locks of its own. `reset()` and `~Context()` run on that thread as well. `reset()` is not thread-safe, and no other `Context` member may run while it executes.

## Decision

1. **`Context::reset()` is the only place the `ContextState` pointer is swapped.** It swaps a plain `shared_ptr`, with no mutex.
2. **Thread contract for `reset()` and `~Context()`.** Both are contract violations (abort, ADR-0003) exactly when `executor->isRunning() && !executor->isThisThread()`. In every other case they run inline on the caller's thread: on the executor thread, or while the executor is not running (before `run()`, after `stop()` or join, never started). `Executor` gains `isRunning()`. No other `Context` member may be called concurrently with `reset()`. This is documented, not enforced, and TSAN stress tests cover it. Starting `run()` on another thread while an inline `reset()` runs is the caller's responsibility.
3. **Reentrancy is forbidden.** `reset()` and `~Context()` called from inside a callable of the same context abort. That covers `post`, `bind`, `bindDeferred`, `then` continuations and `onStop` handlers, because the callable and its captures would be destroyed while still executing. `ContextState` keeps a plain `callbackDepth` counter, incremented around every callable invocation and every `onStop` handler, and `reset()`/`~Context()` call `assertThat(callbackDepth == 0)`. Call `reset()` or destroy the context after the callable returns, or from a task of a different context. Calling `reset()` or destroying a different context from a callback is allowed.
4. **Order inside `reset()`:** install the new state first, then call `request_stop()` on the old one. Work that an `onStop` handler or a destructor registers on the context lands in the new generation.
5. **Everything that releases user objects runs on the executor thread:** `request_stop()`, the `stop_callback`s that empty callable slots (`post`, `bind`, `bindDeferred`, `then`), and `onStop` handlers. A slot is a plain `std::optional<F>` (one-shot continuations are moved out before the call). Because of decision 3 nothing can retire a slot while its callable runs, so there is no per-callable state flag and no atomic. `retire()` and the wrapper's `runNow()` assert `executor->isThisThread()` while the executor is running.
6. **`std::stop_source` / `std::stop_token` stay internal** (ADR-0002) as the registry that finds every slot of a context. They are used instead of `weak_ptr::lock()`, because a thread in the middle of `post` could otherwise hold the last `shared_ptr` and destroy the old state and its captures off-thread. No `std::stop_token` appears in the public API. `Context::stopToken()` and `Promise::stopToken()` are dropped from this version, with the abandonment rule (AS-BK-008/012/013, AS-CX-005). `Context::onStop(f)` is the only public cancellation hook. They can be added later without breaking anything.
7. **Breaking a chain across contexts:** when a continuation is retired its output `Promise` is destroyed and the output state breaks. A downstream continuation of a different context (`.then(ctxA, f1).then(ctxB, f2)`, reset `ctxA`) is not destroyed on the breaking thread. Its release is posted to its own context's executor, and `f2` and its captures die there. Within one context, or if already on that thread, the release is inline. A dead executor follows decision 9. `map()` continuations have no context: their captures are destroyed on the thread that breaks the chain, so `map` callables must have thread-agnostic captures (they already must be `noexcept`, AS-FP-022).
8. **Executors a `Context` binds to are serial by construction:** `EventLoop`, a `Thread`'s executor, `AsioExecutor` and `TestExecutor`. `AsioExecutor` owns its `io_context` and drives it only from `run()`/`poll()`, and constructing it with a multi-thread `io_context` is not allowed. Calling `ioContext().run()` from extra threads breaks the contract. No `isSerial()` query is added.
9. **Dead executor:** tasks the executor drops without running (stopped, or destroyed) release their captures when the executor destroys them. `Executor` must outlive its `Context`s' users. A `post(delay, task)` arm stays queued with an emptied slot until its deadline; this is accepted.

## Consequences

- `reset()` and `~Context()` have an executor-thread contract; AS-CX-010 ("`reset()` is thread-safe") and the earlier mutex-guarded swap are removed.
- Registering on an already stopped context cannot happen, because no `Context` member runs concurrently with `reset()` and the swap precedes the stop.
- ADR-0006's hazard shrinks to destruction while the executor is not running and a callback is somehow still executing elsewhere, which the contract excludes. An off-thread owner destruction aborts instead of racing.
- `Executor::isRunning()` is new; `isThisThread()` keeps its meaning (true only while running, on the running thread).
- Tests:
  - death tests: `reset()` and `~Context()` off the executor thread while running, and reentrant `reset()`/`~Context()` from `post`, `bind`, `then` and `onStop`;
  - capture-destruction-thread assertions;
  - TSAN stress: callbacks against `reset()`, and foreign-thread use of already obtained wrappers;
  - cross-context chain test: reset `ctxA`, assert `f2`'s captures die on `ctxB`'s thread;
  - `reset()`/`~Context()` while the executor is not running, inline;
  - unrun-task test with a destroyed executor.

## Alternatives considered

- **Post `reset()` to the executor when called off-thread:** rejected. It makes `reset()` asynchronous, makes the call right after it target the old generation, and needs a core object so the posted task survives `~Context`. Off-thread `reset()` is a contract violation instead.
- **Block the caller until the executor ran the teardown:** rejected, deadlock when the executor thread waits on the caller.
- **Allow reentrant `reset()` with a `shared_ptr<F>` slot or a per-callable state flag:** rejected for simplicity. It still allows `reset()` while a callable of the same context is running, but adds either a refcount per call or a state machine; forbidding it is simpler and checked by an assertion.
- **Keep today's behaviour** (stop and destroy on the caller's thread, documented hazard): rejected, it does not give affinity.
- **`weak_ptr` lock check:** rejected for teardown affinity, see decision 6.
- **Destroy downstream continuations on the thread that broke the chain:** rejected, it destroys `ctxB`'s captures on `ctxA`'s thread, see decision 7.
