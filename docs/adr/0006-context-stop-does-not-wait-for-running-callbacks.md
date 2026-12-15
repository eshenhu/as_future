# Stopping a context does not wait for callbacks already running

> **Amended by [ADR-0009](0009-context-reset-runs-on-the-executor-thread.md).** `reset()` and `~Context()` now abort when the executor is running and the caller is not its thread, and when called from the context's own callables. A stop therefore never overlaps a running callback. The text below is the original decision; its hazard remains only for the cases ADR-0009 does not cover (a custom executor that violates the single-thread contract).

`~Context()` and `Context::reset()` request stop and return immediately. If one of the context's callbacks is running at that moment on another thread (the context's executor thread), it is not preempted and is not waited for. Callbacks that capture `this` of the context's owner are therefore only safe if the owner is destroyed on the context's executor thread, or after that executor's thread has been joined.

We considered making `~Context()` block until an in-flight callback finishes, which would make `this` captures safe from any thread, but it introduces deadlocks when a callback waits for the destroying thread. Stopping a context does not wait. The rule is documented instead.
