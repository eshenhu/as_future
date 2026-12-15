# as_future

A non-blocking Future/Promise library for event-loop based C++ programs: producers fulfill promises, consumers attach continuations that run on the thread and within the lifetime chosen by a context.

## Language

### Values and handles

**Promise**:
The producer-side handle through which a single result is delivered exactly once.
_Avoid_: Resolver, setter

**Future**:
The consumer-side handle to a result that may not exist yet, to which at most one continuation can be attached.
_Avoid_: Task, handle, deferred

**Fulfilled**:
The state of a promise after its result has been delivered.
_Avoid_: Resolved, completed, set

**Ready**:
The state of a future whose promise has been fulfilled.
_Avoid_: Done, completed, available

**Broken**:
The state of a future that can never become ready, because its last promise was destroyed unfulfilled or the continuation producing it was cancelled.
_Avoid_: Failed, errored

**Continuation**:
The callable attached to a future with `then()`, run on its context's executor once the future is ready.
_Avoid_: Callback, handler, listener

**Inline continuation**:
A transformation attached with `map()` that runs on the thread fulfilling the upstream promise, without a context.
_Avoid_: Synchronous continuation, direct callback

### Signals

**Signal**:
A notifier that any number of subscribers attach to and that can be notified many times, in contrast to a promise, which is fulfilled once. Never the operating-system mechanism: that one is a **POSIX signal**.
_Avoid_: Event, observable, topic

**Notify**:
Invoke every active subscriber of a signal with the same arguments.
_Avoid_: Emit, fire, publish

**Subscriber**:
The callable attached to a signal with `subscribe()`, run on every notification until its subscription ends. Unlike a continuation it runs many times.
_Avoid_: Listener, observer, slot, callback

**Subscription**:
The RAII token returned by a synchronous `subscribe()`; destroying or resetting it ends the subscription, and the subscriber is never invoked again.
_Avoid_: Connection, handle, registration

**Attribute**:
A value together with a signal that is notified when the value changes.
_Avoid_: Property, observable value

### Errors

**Expected**:
A value that holds either a result of type `T` or an error of type `E`. Errors are values: the library never throws.
_Avoid_: Result, outcome, status

**FutureExpected**:
A future of an `Expected`, the only futures that `whenOk()` is defined on.
_Avoid_: ResultFuture, FutureResult

**whenOk**:
A continuation of a future of `Expected` that runs only when the future holds a value, and forwards an error unchanged.
_Avoid_: Success handler, onSuccess, then-if-ok

### Execution

**Executor**:
A single-threaded event loop that runs posted tasks sequentially on one thread.
_Avoid_: Scheduler, dispatcher, event queue, run loop

**Timer**:
A single-owner task bound to one executor, armed to run once or at a fixed interval until it is stopped.
_Avoid_: Timeout, watchdog, scheduled task

**Context**:
The single-owner object that defines both the lifetime of bound work and the executor it runs on.
_Avoid_: Scope, strand, owner

**Stop**:
The moment a context is reset or destroyed, after which none of its pending work runs and its captured resources are released, on the context's executor thread.
_Avoid_: Cancel (for contexts), invalidate, abort

**Stop handler**:
A callable registered with `Context::onStop()`. The context owns it and runs it once, on the thread that stops the context, after everything bound to the context was released. It cannot be unregistered.
_Avoid_: Cleanup token, subscription, destroy callback

**Generation**:
The state a context has between two resets. `reset()` ends one generation and starts the next on the same executor; wrappers of an earlier generation do nothing.
_Avoid_: Epoch, session, version

**Bind**:
Wrapping a callable so that it runs through a context and becomes a no-op once that context stops.
_Avoid_: Attach, register, guard

**Thread**:
A dedicated OS thread that owns and runs its own executor.
_Avoid_: Worker, WorkerThread

**Nested future**:
A `Future<Future<U>>`. Its continuation receives the inner `U` once both futures are ready, and `unwrap()` flattens it into a `Future<U>`.
_Avoid_: Chained future, future of future

**Test runtime**:
The runtime that the test fixture starts for each test, with exactly one `TestExecutor` on the test thread and a virtual clock.
_Avoid_: Mock runtime, fake executor

**processEvents**:
The test-runtime call that runs the due tasks of the test executor, and optionally advances its virtual clock by a step.
_Avoid_: Pump, drain, tick

### Composition

**Composition input**:
A `Future<T>` rvalue whose `T` is not itself a future, passed to `whenAll`, `whenAny` or `expiresIn`. A `Future<void>` contributes `std::monostate`.
_Avoid_: Operand, source future

**Timeout**:
The empty tag `as::Timeout`, the result of `makeTimeout`; it says only that the delay has passed. It is a delayed `Context::post`, not a Timer.
_Avoid_: Deadline, timer future

**Offload**:
Running a function on a worker `Thread` with `execute(thread, f, args...)` and continuing on a context with its result. There is no thread pool in v1.
_Avoid_: Dispatch, submit

### Application

**Application**:
The facade a program's `main()` uses: it reads the command line, starts the runtime, runs the program's start and stop steps on the main thread, and turns a termination request into an orderly stop.
_Avoid_: App framework, program, service

**Options**:
The command-line options of an application, declared before it runs and read once it starts.
_Avoid_: Arguments, flags, config

**POSIX signal**:
The operating-system notification (such as SIGINT or SIGTERM) delivered to the process. Always written with "POSIX"; the bare word "signal" means the library's **Signal**.
_Avoid_: Signal (unqualified), interrupt, Linux signal

**Termination request**:
A POSIX signal that asks the process to end (interrupt or terminate), which an application turns into a stop of itself.
_Avoid_: Kill, shutdown signal

**Main thread**:
The thread that `Runtime::initialize()` bound for the current generation. `Application::run()` calls `initialize()` on the thread that called `run()`, so that thread is the main thread of the run; other threads reach its executor through `Executor::mainThread()`.
_Avoid_: UI thread, primary thread

### Logging

**Log context**:
A named, short-ID category that groups log messages and carries its own level filter; never called just "context".
_Avoid_: Logger, category, channel, context (unqualified)

**Sink**:
The replaceable destination that receives every emitted log message.
_Avoid_: Backend, appender, handler

### Runtime

**Runtime**:
The process-wide component that decides how each thread's executor is created.
_Avoid_: Framework, environment

**Generation**:
The period between a runtime's initialization (explicit, or implicit on the first `thisThread()` without one) and its termination; executors created in one generation are never reused in the next.
_Avoid_: Session, epoch
