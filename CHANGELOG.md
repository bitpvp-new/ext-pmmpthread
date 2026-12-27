# Changelog

## Unreleased

- Fixed `ThreadSafe` objects stored by a merge (e.g. `ThreadSafeArray::fromArray()`) being destroyed while still referenced when the destination had no local property table yet.
- Added `Channel`, with bounded/unbounded FIFO storage, blocking and nonblocking operations, timeouts, close semantics, and pollable event-loop streams.
- Added `ClosureChannel`, with safe closure validation, per-receiver closure copies, `run(...$args)`, `runPending(...$args)`, and timed execution.
- Rejected non-thread-safe closure captures and guarded closure copying against an exited owner context.
- Added PHPT coverage for channel semantics, close wakeups, timeout behavior, closure execution context, event-stream acknowledgment, and repeated producer/consumer cycles.
