# Signals are in scope, as a separate library with lazy pruning

`as_future` has `as::Signal<Args...>`, `as::Subscription` and `as::Attribute<T>`, shipped as their own Bazel target `//:signal`, so the core `//:as` is unchanged and programs that do not use signals do not link them.

A per-context registry of listeners was rejected. ADR-0002, ADR-0009 and ADR-0010 leave a context owning an executor, a `std::stop_source` and its `onStop` handlers, and nothing else. A signal therefore cannot register its contextual subscribers with the context.

Instead a contextual subscriber is a `bindDeferred` wrapper (AS-CX-018, AS-CX-019). After the context stops, the wrapper does nothing and its captures are already released (AS-CX-015). The signal keeps a small empty entry for it and removes the entry lazily, at the next `notify` or `subscribe`, when the entry reports that its context stopped.

## Consequences

- `Context` does not change. No new hook, no new registry, and no `onStop` registration per subscription (a handler cannot be unregistered, ADR-0010, so a long-lived context that subscribes repeatedly would accumulate them).
- A signal that is never notified again keeps the empty entries of stopped contexts until it is destroyed. They hold no captures and cost one list node each.
- The wrapper needs one internal query, "is my context stopped". `context_bind.h` already tests the stop token for the same purpose, so this adds no public API.
- Synchronous subscribers are owned by the signal's list through a weak reference, and by the `Subscription` through a strong one (AS-SB-002). `Subscription::reset()` never waits for a running invocation on another thread, as ADR-0006 does for context stop (AS-SB-003). Waiting would be a blocking call, which ADR-0004 rules out.
- `Signal` is not movable, so there is no moved-from signal that could crash on use. Owners that must move a signal hold it in a `std::unique_ptr`.
- `Attribute<T>` keeps its value behind a mutex, so `value()` and `set()` are safe from any thread and there is no `std::atomic` trait. The lock order is attribute mutex, then signal mutex, never the reverse, and no user code runs under either lock.
- Deferred, not rejected: `Signal::when()` and `Attribute::when()` (a composition of `next()` and `expiresIn`), `subscribe(executor, f)` (an executor is reached through a `Context`), and `Signal::connect()`. Each can be added later without changing v1.
- Reversing this decision means removing a public target and its three headers, which breaks every user of them. That is why it has an ADR.

## Considered Options

- **A registry of subscribers inside `Context`:** rejected. It would add the per-context registry that ADR-0002, ADR-0009 and ADR-0010 rejected, and every stop would have to walk it.
- **Eager unlink through `Context::onStop` per subscription:** no new mechanism, but handlers cannot be cancelled (ADR-0010), so repeated subscriptions leak until the context stops.
- **Eager unlink through a new internal stop-linked hook on `Context`:** the most precise, but it is new `Context` surface that must obey the stop-callback and lock rules of `instruction.md` section 5. Lazy pruning gets the same observable behaviour without it.
- **Keep Signals out of scope:** the previous decision. Reversed because event-style, many-shot notification is the missing counterpart of the one-shot `Future` for the state-change use case (`Attribute`), and, once that registry is not needed, adding signals does not change `Context`.
