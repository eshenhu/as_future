# No blocking get()/wait() on futures

`as::Future` has no `get()`, `wait()` or `waitFor()`, not even in a test-only target. Futures are designed for event loops: results are consumed by continuations on a context's executor. Blocking accessors invite deadlocks (waiting on the very thread that must fulfill the promise) and make "is this code asynchronous?" ambiguous.

Tests instead run under a test runtime whose `TestExecutor` has a virtual clock: `processEvents()` runs due tasks and advances time deterministically, and `TestPromise`/`ReturnFuture()` drive mocked asynchronous interfaces. Real-thread behaviour is covered by separate stress tests under the default runtime.

## Considered Options

- Public `wait()`/`get()` like `std::future`: rejected (deadlock-prone, encourages blocking).
- A test-only real-time `waitFor(future, timeout)`: rejected (slow, flaky, hides missing event processing).
