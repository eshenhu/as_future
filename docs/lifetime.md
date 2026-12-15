# Lifetime of a continuation

This document says when a continuation, and the captures it owns, is invoked, released or kept. The same invariants are listed in `docs/plan.md` under Ownership and cancellation. The rules are in `docs/spec.md` (areas FP and BK); this file explains how the pieces fit.

## The objects

- **Promise** (`as::Promise<T>`): owns the one-shot state through a `PromiseOwner`. When the last copy is destroyed, the state is broken if it is still pending (AS-BK-001).
- **Future** (`as::Future<T>`): a handle to the same state. Destroying every future does not cancel a continuation (AS-FP-028).
- **Continuation job** (`ContinuationJob`): the callable of `then()` and the promise of the future that `then()` returned. It sits in a `StopSlot`, which registers a stop callback on the context's stop token.
- **Context** (`as::Context`): an executor, an internal stop source and the list of its `onStop` handlers. Destroying it, or `reset()`, requests the stop (AS-CX-003).
- **Slot** (`StopSlot`): holds one callable of a context in a plain `std::optional`, with a stop callback that empties it. `post`, `bind`, `bindDeferred` and `then` all keep their callable in a slot. A one-shot callable is moved out with `take()` before it runs; a `bind` wrapper borrows it with `get()` and shares the slot between its copies and its queued calls (AS-CX-015 to AS-CX-017).

## The path of a value

1. `then(context, f)` creates the output promise and its future, and moves `f` and the output promise into the slot. It then attaches a delivery function to the source state (AS-FP-007).
2. The delivery function posts a task to the context's executor, and the task holds the slot (AS-FP-008).
3. `fulfill(value)` moves the value and the continuation out of the state under its mutex, and calls the continuation after unlocking (AS-FP-026). The continuation posts; `f` never runs on the fulfilling thread.
4. The task takes the job out of the slot, calls `f` with the value, and fulfills the output promise with the result (AS-FP-014).
5. The order of `then()` and `fulfill()` does not matter. If the state is already ready, `then()` calls the delivery at once, which posts (AS-FP-009).

`map()` is the exception: it has no context and no task. The callable runs inline on the thread that fulfills the source, or on the calling thread if the source is already ready (AS-FP-020).

## When the callable is released

| Event | What happens to `f` and its captures | Downstream | Rules |
|---|---|---|---|
| The task ran | `f` is destroyed with the job, after the output promise is fulfilled. | Fulfilled with the result. | AS-FP-007, AS-FP-014 |
| The context stops before the task ran, or before any value arrived | The stop callback empties the slot on the stopping thread, even if a task is still queued. `f` and the output promise are destroyed there. | Broken. | AS-BK-003, AS-CX-007 |
| The last source promise dies unfulfilled | The delivery is destroyed after unlocking, so `f` is released there. | Broken. | AS-BK-001, AS-BK-002 |
| `then()` on a state that is already broken | `f` is destroyed without being invoked, before `then()` returns. | The returned future is broken. | AS-BK-007 |
| `f` throws | The job is destroyed while the task unwinds, so the output promise is destroyed unfulfilled. The exception goes to the executor's handler. | Broken. | AS-BK-004 |
| The source value was delivered and its task posted | Destroying the source does not retract the task. `f` still runs unless its context stops first. | As the task runs. | AS-BK-006 |

Breaking propagates down a chain: a broken output promise breaks the continuation attached to it, and that releases its callable, and so on (AS-BK-002).

## Rules that hold everywhere

- No continuation, inline or context-bound, runs while the shared-state mutex is held. A continuation may therefore drop the last handle of its own source (AS-FP-026).
- A stop callback never takes the state mutex, and a stop callback is never destroyed while a mutex is held (`docs/plan.md`, Ownership and cancellation).
- Each continuation has at most one callable. A second `then()` or `map()` on the same state is a contract violation (AS-FP-013).
- `map()` callables must not depend on a thread, because a broken `map()` releases its captures on the thread that breaks the chain (AS-BK-016).

## Release across contexts

When a state breaks (its last `Promise` dies, or the stop of an upstream context destroys the job that owns the output promise), the continuation attached to it is destroyed unrun on the thread that breaks the chain. For a `then()` continuation that would destroy the callable and its captures on the wrong thread when it belongs to another context. The continuation therefore releases its job like this (AS-BK-015):

- Inline, when the breaking thread runs the executor of the job's context, or owns it without driving it at the moment (`Executor::thisThread()`), or when that context stopped already (the stop released the job).
- Otherwise the last reference to the job moves into a task posted to the context's executor, and is dropped there. If the executor never runs that task, its captures are released when the executor destroys the task.

`map()` has no context, so its captures die on the breaking thread (AS-BK-016). The check calls `Executor::thisThread()` only on the cross-thread path, so a thread without an executor gets one created there.

## Composition: who owns the helper

`whenAll` and `whenAny` attach `then(context, ...)` to each input. Every inner continuation holds a `shared_ptr` to one helper (`WhenAllState` or `WhenAnyState`), and nothing else does: not the caller, not the result future. The helper owns the output promise (`whenAny`: in an `std::optional`, so the first delivery can empty it) and the slots for the results. All inner continuations run on the executor thread of one context, so the helper needs no atomics (AS-CM-007), and its last release happens there too (AS-CX-028).

| Event | Result of `whenAll` | Result of `whenAny` | Rules |
|---|---|---|---|
| An input is fulfilled | Stored in its slot; the last one fulfills the result. | The first one fulfills the result and empties the promise; later ones are ignored. | AS-CM-001, AS-CM-005 |
| An input is broken | Its continuation is released. The result stays pending while others can still deliver, and breaks once every input is ready or broken. | Ignored. The result breaks only when every input is broken. | AS-CM-003, AS-CM-017 |
| The context stops | Every inner continuation is released, the helper dies with its promise unfulfilled, and the result is broken. | The same, if no input was ready yet. | AS-CM-003, AS-CM-017 |

A broken result breaks the continuation attached to it, so its captures are released as for any chain (AS-BK-002). The promise dying in the helper's destructor is what breaks the result; there is no explicit "broken" call.

`makeTimeout` and `execute(context, ...)` post a task that owns the promise. A stop skips the task and destroys it, which breaks the future (AS-CM-010, AS-CM-014); so does a throwing function. A timeout whose future was ignored stays queued until it is due or the context stops (AS-TM-033). `execute(thread, ...)` fulfills the promise on the worker, so a continuation attached to the future still runs on its own context.

## Stop, `reset()` and reentrancy

- **What a stop does.** `requestStop()` first requests the stop on the internal source, which runs the stop callbacks that empty every slot, then runs the `onStop` handlers in registration order. Each handler is destroyed right after it ran. All of it happens on the calling thread (AS-CX-020, AS-CX-028).
- **Order inside `reset()`.** The new state is installed first, then the old one is stopped. Work that a handler or a releasing destructor registers on the context therefore belongs to the new generation and runs normally (AS-CX-027). Wrappers obtained before `reset()` stay bound to the old state and do nothing.
- **Thread contract.** `reset()` and `~Context()` abort when the executor is running and the caller is not its thread, so a stop never overlaps a running callback (AS-BK-005, AS-CX-025, ADR-0009). Slots assert the same on `take()`, `get()` and when they are emptied.
- **Reentrancy.** A counter of running callables (a posted task, a `bind` or `bindDeferred` call, a `then` continuation, a stop) is kept in a scope guard, so it is balanced when a callable throws. It is shared by all generations of a context, so a handler that calls `reset()` during a reset aborts as well. `reset()` and `~Context()` abort when it is not zero (AS-CX-026). Resetting a different context from a callable is allowed.

There is no abandonment signal in v1. A pending continuation is only ever released by the stop of its context, by a break, or by a throw (AS-BK-008 to AS-BK-013 are withdrawn, ADR-0009).

## Signal subscribers: who owns them

A signal does not own a synchronous subscriber. A contextual or `next()` subscriber has no token, so the signal owns it.

| Kind | Strong reference | The signal holds | Ends when |
|---|---|---|---|
| `subscribe(f)` | The `Subscription` | A weak reference in the ordered list | `reset()`, the destructor of the token, or the death of the signal (the token then does nothing) |
| `subscribe(context, f)` | The signal (`SignalCore::m_owned`) | The entry, plus a weak reference in the list | The context stops (the entry is dropped at the next `notify` or `subscribe`, AS-SG-010), or the signal dies |
| `next()` | The signal, like a contextual one | The entry | The first notification (dropped at the next `notify` or `subscribe`), or the death of the signal, which breaks the future (AS-SG-012) |

- **Snapshot.** `notify` copies the weak list under the signal's mutex, then locks each entry outside it. The snapshot holds a strong reference only while a subscriber runs, and releases it right after the call. No lock is held while a subscriber runs or is destroyed (AS-SG-005, AS-SB-003), so a subscriber may subscribe, notify, reset its own token or destroy its signal.
- **Ending a subscription.** `reset()` marks the subscriber inactive and removes it from the list. It does not wait for a running call. A notification that already took its snapshot sees the flag and skips the subscriber; a call that has started completes, and the subscriber's captures are destroyed by whoever releases the last reference (AS-SB-002, AS-SB-003).
- **A contextual subscriber is a `bindDeferred` wrapper.** It shares the callable model of the wrapper (AS-CX-015, AS-CX-017): the stop of the context empties the slot at once, so the captures are released on the stopping thread, and a task that is already queued finds an empty slot. A notification posted to a live context survives the death of the signal (AS-SG-009), because the queued task owns the shared callable.
- **Lazy pruning.** `Context` has no registry (ADR-0011). The signal asks each owned entry whether it is obsolete (its context's stop token is set, or a `next()` subscriber delivered) at the start of `notify`, `subscribe` and `next`. Obsolete entries are moved out under the mutex and destroyed after it is released, because their destructors take it again. Until then an entry holds no captures and posts nothing.
- **Attribute.** `set` and the replay of `subscribe` share the attribute mutex, taken before the signal's mutex. Contextual subscribers are posted under it (no user code); synchronous ones run after it is released (AS-AB-009).

## Application: what a run owns

`Application::run()` owns the runtime generation, the executor of the main thread, the `Context` on that executor, and the termination handlers (SIGINT and SIGTERM, when the executor supports them). It creates them after the command line has been accepted, and it releases them when the executor stops, before `run()` returns.

The release order is the lifetime that matters. The termination handlers are removed first. The application's core, which owns the context, is destroyed next, and that happens before `Runtime::terminate()` ends the generation. The main-thread executor belongs to that generation, so it ends with it.

Objects the program creates in `onStart` are not owned by the application. Release them in `onStop`. `onStop` runs while the context is still alive. Once its future is ready the executor stops, `run()` returns, and the context has already been destroyed. Releasing those objects after `run()` returns is too late.

