# Timer on the shared task queue

`as::Timer` is part of the executor contract: a repeating task that can be stopped, restarted, and queried for the time left, which a one-shot delayed `post` cannot express. I/O watches stay out of that contract. POSIX signals are the optional `SignalCapable` interface, not part of every executor.

One timer implementation arms and cancels work on the shared task queue used by `EventLoop` and `AsioExecutor`. `TestExecutor` runs this same timer (AS-TS-002). Asio continues to only wait. The next periodic arm is due at `firedDue + interval`, so every executor keeps the same cadence. A timer method called from any thread but the one that created it aborts, in line with contract violations aborting in every build.

## Considered Options

- No timer, only delayed `post`: rejected. A delayed task cannot be cancelled, does not repeat, and does not report remaining time.
- A separate timer per backend: rejected. Separate timer implementations drift apart, and a second timer type would undo the single task queue.
