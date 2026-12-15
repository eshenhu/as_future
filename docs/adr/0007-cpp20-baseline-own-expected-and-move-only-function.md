# C++20 baseline, with our own Expected and MoveOnlyFunction

The library is built as C++20 (`-std=c++20`). `as::Expected` and `as::MoveOnlyFunction` are our own types, not aliases of `std::expected` and `std::move_only_function`.

Both std types are C++23, and neither is a usable replacement today. Checked on 2026-11-19: `std::move_only_function` is absent from libc++ 21 and 23 and from Apple's libc++ 17, even with `-std=c++2c`, so moving to C++23 would not remove the need for our own. `std::expected` exists, but only when compiling as C++23. The std types also differ from what the spec promises: an empty `std::move_only_function` call is undefined behaviour (we abort, AS-MF-003), there is no strong exception guarantee or inline-storage promise (AS-MF-006, AS-MF-008), and `std::expected::value()` throws while the library does not (AS-ER-003).

Our types must stay API-compatible with the std ones (member names, `Unexpected`, `and_then`/`transform`, call operator), so that moving the baseline to C++23 later can turn them into aliases without changing client code.

## Considered Options

- **C++23 with `Expected` as an alias of `std::expected`:** rejected for now. It forces C++23 on every client for one type, and replaces the abort-on-misuse rule (AS-ER-003) with throwing or undefined behaviour.
- **C++23 with `MoveOnlyFunction` as an alias where the standard library has it, our own elsewhere:** rejected. Two implementations with different behaviour on different platforms.
- **C++20 with our own types (chosen).** One behaviour on every platform, and the spec rules stay as written.

Revisit when libc++ ships `std::move_only_function` and the supported toolchains all accept C++23.
