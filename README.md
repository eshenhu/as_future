# as_future

`as_future` is a non-blocking Future/Promise library for event-loop based C++20 programs (namespace `as`). You describe what happens when a result arrives. The thread that runs that work is an executor you choose, and that executor runs one posted task at a time.

When a promise is fulfilled, the future becomes ready. A continuation runs on a context.

## One thread, so no lock of yours

An `Executor` is a single-threaded event loop. Anything posted to it runs on that one thread, in order. Post from a `Thread` that is doing slow work, or from another executor. The continuation then updates the state that lives on the receiving thread.

That state is touched by one thread only, so you do not take a lock to protect it. The sample `chained_then` shares one string this way. The library still synchronises its own shared state. Your program does not add a mutex for data that stays on the executor.

```cpp
downloadImage(42)
    .then(context, [](const Image& image) { return encodeImageBase64(image); })
    .then(context, [](const std::string& encoded) { saveEncodedImage(encoded); });
```

A `Context` owns that executor and the lifetime of the work bound to it. When the context stops, a pending continuation does not run, and what it captured is released on the executor's thread.

A promise is fulfilled exactly once, from the producer side. The future is what a caller holds. It has no blocking `get()` or `wait()`, and no `waitFor()`. Attach one continuation with `then`. Chain another `then` for the next step. `map` is the inline continuation: it takes no context, and it runs on the thread that fulfills the promise.

Futures do not carry exceptions. Expected failures are values (`Expected`). `whenOk` continues only when that value is present and forwards an error unchanged.

## What this version leaves out

There is no `ThreadPool` in this version, and no Windows/MSVC. POSIX signals are not part of the executor contract. A `Signal` is a many-shot notifier, separate from a one-shot future. `Application` is an optional `main()` facade. The core does not depend on it.

## Depend

```starlark
bazel_dep(name = "as_future", version = "0.1.0")
```

## Contract

A contract violation aborts in every build, not only in a debug build. A second continuation, fulfilling a promise twice, or a second future from one promise are violations.

## Further reading

The [API reference](https://eshenhu.github.io/as_future/) is the Doxygen site on GitHub Pages.

The lifetime of a continuation is in [docs/lifetime.md](docs/lifetime.md). Recorded decisions are in [docs/adr/](docs/adr/). The behaviour spec is [docs/spec.md](docs/spec.md).

Samples under [examples/](examples/): `promise_from_thread`, `chained_then`, `when_all`, `bind`, `when_ok`, `map_and_then`, and `application`. `bazel test //...` builds the samples and does not run them. `bazel run //examples:<name>` runs one.
