# API reference

This page summarizes the public methods. The corresponding `.stub.php` files contain signatures used by IDEs and arginfo generation.

## ThreadSafe

- `notify() : bool`, `notifyOne() : bool`: wake all or one waiter.
- `synchronized(Closure $function, mixed ...$args) : mixed`: run a callback while holding this object's monitor.
- `wait(int $timeout = 0) : bool`: wait in microseconds while holding the monitor; zero waits without a timeout.
- `getIterator() : Iterator`: iterate stored members.

## ThreadSafeArray

- `fromArray(array $array) : ThreadSafeArray`: recursively convert supported values.
- `merge(array|object $from, bool $overwrite = true) : bool`.
- `count() : int`, `shift() : mixed`, `pop() : mixed`, `chunk(int $size, bool $preserve = false) : array`.
- `offsetGet`, `offsetSet`, `offsetExists`, and `offsetUnset` implement `ArrayAccess`.

## Runnable

- `run() : void`: implement the unit of work.
- `isRunning() : bool`, `isTerminated() : bool`: inspect execution state.

## Thread

- `start(int $options) : bool`, `join() : bool`, `isStarted() : bool`, `isJoined() : bool`.
- `getCreatorId() : int`, `getThreadId() : int`.
- `getCurrentThread() : ?Thread`, `getCurrentThreadId() : int`, `getRunningCount() : int`.
- `getSharedGlobals() : ThreadSafeArray`.
- Inheritance constants: `INHERIT_NONE`, `INHERIT_INI`, `INHERIT_CONSTANTS`, `INHERIT_FUNCTIONS`, `INHERIT_CLASSES`, `INHERIT_INCLUDES`, `INHERIT_COMMENTS`, `INHERIT_ALL`, and `ALLOW_HEADERS`.

## Worker

- `start()` and `join()` are inherited from `Thread`.
- `stack(Runnable $work) : int`, `unstack() : ?Runnable`, `getStacked() : int`.
- `collect(?callable $function = null) : int`, `collector(Runnable $collectable) : bool`.
- `shutdown() : bool`, `isShutdown() : bool`.
- Override `run() : void` for worker startup initialization.

## Pool

- `__construct(int $size, string $class = Worker::class, array $ctor = [], int $options = Thread::INHERIT_ALL)`.
- `submit(Runnable $task) : int`, `submitTo(int $worker, Runnable $task) : int`.
- `collect(?callable $collector = null) : int`, `resize(int $size) : void`, `shutdown() : void`.

## Channel

- `__construct(int $capacity = 0)`: zero means unbounded.
- `send(mixed $value) : void`, `trySend(mixed $value) : bool`.
- `receive(?float $timeout = null) : mixed`, `tryReceive() : mixed`.
- `close() : void`, `isClosed() : bool`, `isClosedAndDrained() : bool`, `count() : int`.
- `getStream() : mixed`: pollable stream for `stream_select` or an event loop read watcher.
- `acknowledge() : void`: clear a signal byte consumed directly and re-arm if messages remain.

## ClosureChannel

- `__construct(int $capacity = 0)`.
- `send(Closure $callback) : void`, `trySend(Closure $callback) : bool`.
- `receive(?float $timeout = null) : Closure`, `tryReceive() : Closure`.
- `run(mixed ...$args) : mixed`, `runWithTimeout(?float $timeout = null, mixed ...$args) : mixed`.
- `runPending(mixed ...$args) : int`.
- `close() : void`, `isClosed() : bool`, `isClosedAndDrained() : bool`, `count() : int`.
- `getStream() : mixed`, `acknowledge() : void`.

## Exceptions

- `NonThreadSafeValueError extends ValueError`: a value or closure capture cannot cross thread boundaries.
- `ConnectionException extends RuntimeException`: a shared pmmpthread object or closure owner cannot be connected to safely.
- `ChannelClosedException extends RuntimeException`: a closed channel cannot send or provide another message.
- `ChannelTimeoutException extends RuntimeException`: a blocking channel operation timed out.

## PocketMine Sleeper compatibility

- `pocketmine\snooze\SleeperHandler::__construct()`, `addNotifier(Closure)`, `removeNotifier(int)`, `sleepUntil(float)`, `sleepUntilNotification()`, and `processNotifications()`.
- `SleeperHandlerEntry::__construct(ThreadSafeArray, int)`, `getNotifierId()`, `createNotifier()`.
- `SleeperNotifier::__construct(ThreadSafeArray, int)`, `wakeupSleeper()`.

The `pmmp\thread\SleeperHandler*` aliases remain available for compatibility.
