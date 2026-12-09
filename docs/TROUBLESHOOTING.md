# Troubleshooting

## Extension fails to load

Check that the PHP binary is ZTS, that the extension was compiled against the same PHP build and architecture, and that the matching pthread library is available on Windows. Run `php --ri pmmpthread` and inspect PHP startup output for missing DLLs or shared libraries.

## “Non-thread-safe value” errors

Only transferable values can cross a thread boundary. Replace a normal array with `ThreadSafeArray::fromArray()`, move mutable shared data into a `ThreadSafe` object, or pass simple scalars. For `ClosureChannel`, inspect both `use (...)` values and a bound `$this`.

## A thread appears stuck

Check whether it is blocked in `join()`, `receive()`, `send()` on a full bounded channel, or `ThreadSafe::wait()`. Every wait needs a path that changes its condition and notifies it. Never wait while holding a monitor that the producer needs.

## Event loop wakes repeatedly

Register the resource returned by `Channel::getStream()`, but normally do not read its readiness byte. Drain messages with `receive()`/`tryReceive()` (or callbacks with `runPending()`). If your code reads bytes itself, call `acknowledge()` after processing. Remove and close the stream once `isClosedAndDrained()` becomes true.

## Closure arrives after its sender exits

The channel cannot safely copy Zend engine structures after the closure's owning context has shut down. Keep the owner alive until receiving thread copies it; otherwise catch `ConnectionException` and send a replacement closure from a live context.

## Debugging

Use a ZTS PHP binary built with debug symbols, reduce the reproducer to one producer and one consumer, add bounded timeouts while diagnosing waits, and enable AddressSanitizer or a thread sanitizer in a dedicated PHP build when available. Never interpret a test run against an older installed DLL as evidence about a modified source checkout.
