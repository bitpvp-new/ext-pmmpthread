# Threading guide

## What this extension provides

`pmmpthread` runs PHP code in additional operating-system threads. It requires a ZTS PHP build. The project CI currently builds PHP 8.1 through 8.5 on Linux and Windows. Other PHP builds and operating systems should be checked against the extension's build requirements before use.

Threads do not share ordinary PHP values. The extension copies supported scalar data and creates local views of shared `ThreadSafe` objects. A normal object or resource cannot safely be placed in a shared object. A `Closure` is copied into the receiving thread, and its bound values must also be transferable.

## First thread

```php
<?php
use pmmp\thread\Thread;
use pmmp\thread\ThreadSafeArray;

class GreetingThread extends Thread {
    public function __construct(private ThreadSafeArray $result) {}

    public function run() : void {
        $this->result[] = 'hello from a worker thread';
    }
}

$result = new ThreadSafeArray();
$thread = new GreetingThread($result);
$thread->start(Thread::INHERIT_ALL);
$thread->join();

echo $result[0], PHP_EOL;
```

`start()` launches `run()` in another thread. `join()` waits for it to finish. In a larger application, prefer `INHERIT_NONE` and load the worker class through the normal autoloader. `INHERIT_ALL` is convenient for single-file examples, but copying a large class table costs time and memory.

Constructor properties are transferred using the same rules as `ThreadSafeArray`. Pass a `ThreadSafeArray`, another `ThreadSafe` instance, or supported scalar values. Convert a regular array with `ThreadSafeArray::fromArray()` before sharing it.

## Shared state and synchronization

Use `ThreadSafe` for objects that need shared mutable state and `ThreadSafeArray` for array-like data. Operations on these objects use their internal monitor. A multi-step invariant still needs an explicit critical section:

```php
$counter->synchronized(function() use ($counter) : void {
    $counter->value = $counter->value + 1;
});
```

`wait()` must be called while the current thread holds the object's monitor, usually from `synchronized()`. The waiter releases the monitor while it waits and reacquires it before returning. Always check the condition in a loop because another thread may change it before the waiter resumes:

```php
$queue->synchronized(function() use ($queue) : mixed {
    while ($queue->count() === 0) {
        $queue->wait();
    }
    return $queue->shift();
});
```

Use `notify()` to wake all waiters after changing the condition. `notifyOne()` wakes one waiter. A notification is not a stored message; protect the condition with the same monitor to avoid missed wakeups.

## Workers and pools

Use a `Thread` for a one-off job with a clear lifetime. A `Worker` keeps its thread context alive and executes queued `Runnable` objects one after another. This avoids the cost of creating a thread for every small task.

```php
<?php
use pmmp\thread\Runnable;
use pmmp\thread\Thread;
use pmmp\thread\Worker;

class SumTask extends Runnable {
    public function __construct(private int $a, private int $b) {}
    public function run() : void {
        echo $this->a + $this->b, PHP_EOL;
    }
}

$worker = new Worker();
$worker->start(Thread::INHERIT_ALL);
$worker->stack(new SumTask(20, 22));
$worker->shutdown();
```

Use `Pool` when several long-lived workers should share tasks. `submit()` chooses a worker; `submitTo()` selects one explicitly. Call `collect()` periodically to release finished tasks and `shutdown()` to stop the pool.

## Common mistakes

- Do not put a `stdClass`, arbitrary user object, resource, or PHP array directly in a `ThreadSafe` property. Use a supported value or convert the array to `ThreadSafeArray`.
- Do not assume that shared mutation is automatically atomic across several reads and writes. Wrap the sequence in `synchronized()`.
- Do not wait while holding a different object's monitor if the other thread needs it to make progress. This can deadlock.
- Join threads before releasing data they still need.
- Avoid `INHERIT_ALL` in production unless the application needs it. Prefer autoloading and `INHERIT_NONE`.
- A closure queued by `ClosureChannel` must be copied before its owning thread exits. If the owner exits first, receiving the closure throws `ConnectionException` instead of accessing freed engine memory.

See [Channels](CHANNELS.md), [API reference](API.md), and [Troubleshooting](TROUBLESHOOTING.md) for communication patterns and method details.
