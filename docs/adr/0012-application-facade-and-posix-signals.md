# An optional application facade, with POSIX signals on the executor

This ADR reverses two earlier exclusions: an application facade and Linux signals in the executor contract (AS-EX-021). `as_future` gains `as::Application`, `as::Options`, `Executor::mainThread()` and an optional executor interface for POSIX signals. The application ships in its own Bazel target `//app`, so the core `//:as` stays std-only and nothing in the core depends on it.

`Application` is a facade for `main()`. It parses the command line with Boost.Program_options (hidden behind a pimpl, so no Boost header is public), starts a `Runtime` generation, where `Runtime::initialize()` binds the calling thread, installs handlers for SIGINT and SIGTERM through the executor, and runs the user's `onStart` and `onStop` steps. A termination request becomes `stop(0)`. Extension is by callbacks, not by subclassing.

Signals are caught by the executor, not by the application. That keeps all POSIX code in one place, and a handler runs as an ordinary task on the executor thread, never in the signal context. Only `AsioExecutor` implements the optional interface `SignalCapable`. `EventLoop` and `TestExecutor` do not, so the core `Executor` contract is unchanged and an application on such an executor logs a warning and installs nothing.

## Consequences

- `//app` depends on `@boost.program_options` and, for POSIX signals, on asio's `signal_set` through `//adapters/asio`. Programs that use only the core link neither.
- `instruction.md` section 12 allows POSIX headers in the asio adapter for signal handling, as it already does for `src/thread_name.cpp`.
- AS-RT-007 and AS-EX-021 are amended, not withdrawn. `Executor::mainThread()`: the first thread to call it in a generation is the main thread, and `Runtime::initialize()` calls it. It never returns an executor of an ended generation.
- `Application::run()` initializes the runtime itself, so it is a contract violation to run it after any `thisThread()` call started an implicit generation.
- This ADR specifies behaviour the contract needs: `stop()` is idempotent, a termination request during `onStart` waits for it, a broken `onStart` future is exit code 1 and still runs `onStop`, and an optional stop timeout gives exit code 124.
- Reversing this decision removes a public target, so it has an ADR.

## Considered Options

- **Subclass with virtual `startUp` / `shutDown`:** rejected. The project's rules prefer composition, and callbacks that return `Future<void>` express the same lifecycle without an inheritance hierarchy.
- **Signals in the application only (self-pipe and a helper thread):** keeps the executor untouched. Rejected: it duplicates what `asio::signal_set` does and adds a thread. The executor catches the signal.
- **A virtual `setSignalHandlers` on `Executor`:** every executor would have to implement or reject it, including the std-only and test ones. The optional interface keeps the core contract as it is.
- **Keep both out of scope:** the previous decision. Reversed because the unified entry point (options, signals, orderly stop) is what makes the library usable for a whole program, not only for its parts.
