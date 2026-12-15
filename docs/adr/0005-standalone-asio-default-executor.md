# Standalone asio as the default executor, selected by label_flag

Each thread's executor is created by the runtime's factory. The factory linked by default is chosen with the Bazel `label_flag` `//executor:default_factory`, which defaults to `as::AsioExecutorFactory` on a **standalone asio** `io_context` (not Boost.Asio). A std-only `as::EventLoop` factory is the alternative. The core `//:as` target never includes asio headers; only the adapter does.

We chose standalone asio as the default executor because it is a production event loop and it integrates with asio-based I/O, without pulling in the Boost dependency tree. The adapter types live in the flat `as` namespace (`as::AsioExecutor`), because an `as::asio` namespace would shadow `::asio` inside library code.

Note: code that needs asio itself gets the context through `as::AsioExecutor::ioContext()`, which returns the executor's `asio::io_context&`. It exists on the adapter type only; the `Executor` contract has no asio accessor.
