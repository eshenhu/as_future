# Changelog

## 0.1.0

First release of as_future, a non-blocking C++20 library for event-loop programs. The public types are in namespace `as`.

### Futures and context

A `Promise` is fulfilled exactly once, and that makes its `Future` ready. A future has at most one continuation, attached with `then()`, which runs on the executor of a `Context` once the future is ready. `map()` is an inline continuation: it runs on the thread that fulfills the promise, without a context. `unwrap()` flattens a nested future.

A context is single-owner. It defines the lifetime of bound work and the executor that work runs on. `bind()` runs through the context when a call may arrive on any thread, and `bindDeferred()` always posts to that executor. `onStop()` runs once, on the thread that stops the context, after bound work has been released. A future whose promise is destroyed before it is fulfilled is broken, and it never becomes ready.

Expected failures are values (`Expected`). `whenOk` is a continuation of a future of `Expected`: it runs only when the future holds a value, and it forwards an error unchanged. The library never throws, and it has no blocking wait.

A contract violation aborts in every build, including a second continuation, fulfilling a promise twice, a second future from one promise, and using an object after it was moved from.

### Executors and timers

An `Executor` is single-threaded and runs posted tasks sequentially on one thread. `Runtime` decides how each thread's executor is created. A `Thread` is a dedicated OS thread that owns and runs its own executor. A `Timer` is bound to one executor and is armed to run once, or at a fixed interval, until it is stopped. `AsioExecutor` is the default executor; `EventLoop` is the standard-library executor.

### Composition

`whenAll` becomes ready with the results of every input, in the order they were passed. `whenAny` becomes ready with the first result. `makeTimeout` becomes ready after a delay; its result is `Timeout`, which only says that the delay has passed. That future is a delayed post on a context, not a `Timer`. `expiresIn` becomes ready with a future's result, or with `Timeout` if the delay passes first. `execute` runs a function on a context, or offloads it onto a `Thread` and continues on a context with the result. There is no thread pool.

### Signals

A `Signal` is a many-shot notifier, not a POSIX signal. Subscribers attach with `subscribe()`, and `notify` can invoke them many times, unlike a promise, which is fulfilled once. A `Subscription` ends a synchronous subscription when it is destroyed. An `Attribute` is a value together with a signal that is notified when the value changes. Signals are a separate library target, and a context has no registry for them.

### Application

`Application` is the optional `main()` facade. It reads command-line `Options`, starts the runtime, and runs start and stop steps on the main thread. A termination request is a POSIX signal, such as SIGINT or SIGTERM, and the facade turns that request into an orderly stop. The core library does not depend on `Application`. POSIX signal handling lives only in the asio adapter.
