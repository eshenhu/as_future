# `onStop` handlers are owned by the context

`Context::onStop(f)` returns `void`. The context keeps `f` in a list and runs it once, in registration order, on the thread that resets or destroys the context, after everything bound to the context was released. `f` and its captures are released right after it ran.

The first version of `as_future` keeps the public API as small as possible. An RAII `StopCallback` type would add a class to the API, a rule about declaring it so that it outlives the context, and a `[[nodiscard]]` trap: dropping the returned object unregisters the handler at once.

## Consequences

- A handler cannot be cancelled. It captures only what outlives the context, or a `std::weak_ptr`. Its captures live until the context stops.
- This is a deliberate, small exception to the "no registries" rule of ADR-0002 and ADR-0009: `ContextState` keeps a plain `std::vector` of handlers. It needs no lock, because `onStop` is a member of the context and has one owner (AS-CX-025). Everything else bound to a context still uses `std::stop_callback`.
- `requestStop()` empties the callable slots first, then moves the list out and runs the handlers. A handler that registers work on the context during `reset()` reaches the new state (AS-CX-027).
- Adding a cancellable variant later is additive, under a new name. Changing the return type of `onStop` is not: callers that ignore the result would silently lose their handlers.

## Considered Options

- `[[nodiscard]] as::StopCallback onStop(f)`: implemented first, then rejected for the first version. Cancellation without a registry is its advantage, and it can come back as a separate function.
