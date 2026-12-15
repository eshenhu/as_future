# Cooperative cancellation via std::stop_source instead of context-owned registries

A context owns only an executor and a `std::stop_source`. Pending work is owned by whoever needs it next: the shared state while a continuation waits for its value, then the queued task. Each piece of work registers a `std::stop_callback` that destroys its callable (and captures) eagerly when the context stops.

The alternative, keeping registries, gives a context an inventory of its work, but couples every item's lifetime to fragile iterator bookkeeping and makes thread-safe `reset()` hard. Pending work is released by its own `std::stop_callback`, and `Context::onStop()` is the cleanup hook, which keeps the ownership graph simple.

## Consequences

- Invariants: a stop callback never takes the shared-state mutex, and a `stop_callback` is never destroyed while any mutex is held. Both are covered by TSAN stress tests.
- A running callback cannot be preempted; see ADR-0006. ADR-0009 makes the stop itself run on the executor thread and forbids it from inside the context's own callables, so a stop never overlaps a running callback.
- The `std::stop_source` is internal ([ADR-0009](0009-context-reset-runs-on-the-executor-thread.md)): it is the registry that finds every slot of a context, and no `std::stop_token` appears in the public API. "Makes thread-safe `reset()` hard" above no longer applies: `reset()` is not thread-safe. No other `Context` member may run while it executes.
