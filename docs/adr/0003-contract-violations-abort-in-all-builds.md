# Contract violations abort in all builds; no tryFulfill()

Fulfilling a promise twice, attaching a second continuation to a future, or taking a second future from a promise are contract violations. They log and abort via `as::assertThat` in every build type, including release, with no opt-out flag. We deliberately offer no `tryFulfill()`. Races between producers (for example a result against a timeout) are resolved inside composition helpers such as `whenAny` and `expiresIn`, which run on a single-threaded context and fulfill exactly once.

The alternatives were debug-only asserts (undefined behaviour in release) or a forgiving `tryFulfill()`. Both hide ownership bugs in the field; we prefer a loud, early failure and a single, strong contract.
