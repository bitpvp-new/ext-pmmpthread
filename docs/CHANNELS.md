# Channels and event loops

## Channel

`Channel` is a FIFO queue for communication between threads. `new Channel()` or `new Channel(0)` creates an unbounded queue. A positive capacity bounds the number of queued messages. On a full bounded channel, `send()` waits for space and `trySend()` returns `false`.

Values use the extension's `ThreadSafeArray` transfer rules: `null`, booleans, integers, floats, strings, enums, `ThreadSafe` objects, and supported socket objects can be sent. Convert a PHP array with `ThreadSafeArray::fromArray()` first. Other objects and resources raise `NonThreadSafeValueError`.

`receive()` waits for an item; pass a timeout in seconds to limit the wait. `tryReceive()` returns immediately and throws `UnderflowException` if the open channel is empty. Closing a channel wakes blocked senders and receivers. A closed channel may still be drained; once empty, receive operations throw `ChannelClosedException`.

```php
use pmmp\thread\Channel;
use pmmp\thread\Thread;

function consume(mixed $message) : void {
    echo "received: $message\n";
}

class Producer extends Thread {
    public function __construct(private Channel $out) {}
    public function run() : void {
        for ($i = 0; $i < 100; ++$i) {
            $this->out->send($i);
        }
        $this->out->close();
    }
}

$channel = new Channel(16);
$producer = new Producer($channel);
$producer->start(Thread::INHERIT_ALL);
try {
    while (true) {
        consume($channel->receive());
    }
} catch (\pmmp\thread\ChannelClosedException) {
    // The producer closed the channel after its final message.
}
$producer->join();
```

## Pollable stream and readiness protocol

`getStream()` returns a socket stream that becomes readable when a channel has messages, or when an empty channel closes. Register it with `stream_select()` or an event loop read watcher. The stream is a readiness signal, not a message stream: normally leave its byte unread and consume messages through `receive()` or `tryReceive()`. When the queue drains, those methods clear the notification under the channel lock. This level-triggered protocol keeps the stream readable while messages remain and avoids polling.

If code reads notification bytes itself, call `acknowledge()` after handling the event. It drains the old signal and writes a new one if messages remain queued. On a closed and drained channel, check `isClosedAndDrained()` and remove the stream from the event loop.

### `stream_select()` example

```php
use pmmp\thread\Channel;
use pmmp\thread\Thread;

function consume(mixed $message) : void {
    echo "received: $message\n";
}

class StreamSelectProducer extends Thread {
    public function __construct(private Channel $out) {}
    public function run() : void {
        $this->out->send('message');
        $this->out->close();
    }
}

$channel = new Channel();
$producer = new StreamSelectProducer($channel);
$producer->start(Thread::INHERIT_ALL);
$stream = $channel->getStream();
$read = [$stream];
$write = [];
$except = [];

while (!$channel->isClosedAndDrained()) {
    $read = [$stream];
    if (stream_select($read, $write, $except, null) === false) {
        throw new RuntimeException('stream_select failed');
    }

    while (true) {
        try {
            consume($channel->tryReceive());
        } catch (UnderflowException | \pmmp\thread\ChannelClosedException) {
            break;
        }
    }
}

fclose($stream);
$producer->join();
```

`stream_select()` waits for readiness without a timer or periodic polling. The extension uses a nonblocking socket pair so the same stream API works with Unix selectors and Windows socket selection.

### ReactPHP example

```php
use pmmp\thread\Channel;
use pmmp\thread\Thread;
use React\EventLoop\Loop;

function consume(mixed $message) : void {
    echo "received: $message\n";
}

class ReactProducer extends Thread {
    public function __construct(private Channel $out) {}
    public function run() : void {
        $this->out->send('message');
        $this->out->close();
    }
}

$channel = new Channel();
$producer = new ReactProducer($channel);
$producer->start(Thread::INHERIT_ALL);
$loop = Loop::get();
$stream = $channel->getStream();
$loop->addReadStream($stream, function ($readyStream) use ($channel, $loop) : void {
    while (true) {
        try {
            consume($channel->tryReceive());
        } catch (UnderflowException | \pmmp\thread\ChannelClosedException) {
            break;
        }
    }

    if ($channel->isClosedAndDrained()) {
        $loop->removeReadStream($readyStream);
        fclose($readyStream);
    }
});
$loop->run();
$producer->join();
```

The callback drains messages through the channel API and leaves the readiness byte alone. A Discord-PHP or other ReactPHP thread can use the same pattern to wake its loop and dispatch queued work.

## ClosureChannel

`ClosureChannel` transports closures and copies each closure's engine structures into the thread that receives it. Call `run(...$args)` in that thread to execute the next closure with thread-local arguments. `runPending(...$args)` executes all currently queued closures with the same arguments. `runWithTimeout(?float $timeout, ...$args)` adds a timeout to a single blocking run.

Closures may capture scalars, arrays containing transferable values, enums, and `ThreadSafe` objects. A closure bound to a non-`ThreadSafe` `$this`, a non-`ThreadSafe` object, resource, reference capture, or unsafe nested closure is rejected with `NonThreadSafeValueError`. Callback arguments passed to `run()` are local to the receiving thread; they do not cross the channel.

```php
use pmmp\thread\ClosureChannel;
use pmmp\thread\Thread;
use pmmp\thread\ThreadSafe;

class JobData extends ThreadSafe {}

class EventThread extends Thread {
    public function __construct(private ClosureChannel $jobs, private JobData $data) {}
    public function run() : void {
        while (!$this->jobs->isClosedAndDrained()) {
            try {
                $this->jobs->runWithTimeout(0.25, $this->data);
            } catch (\pmmp\thread\ChannelTimeoutException) {
                // Continue checking the thread's shutdown condition.
            } catch (\pmmp\thread\ChannelClosedException) {
                return;
            }
        }
    }
}

$jobs = new ClosureChannel();
$data = new JobData();
$eventThread = new EventThread($jobs, $data);
$eventThread->start(Thread::INHERIT_ALL);
$jobs->send(static function (JobData $data) : void {
    $data->lastJob = 'refresh';
});
$jobs->close();
$eventThread->join();
```

The closure runs only in the thread calling `run()` or `runPending()`. Keep the closure's owning thread alive until the receiver has copied it; if that owner exits first, the channel raises `ConnectionException` safely.

## Exceptions

- `ChannelClosedException`: send on a closed channel or receive after it is closed and drained.
- `ChannelTimeoutException`: a timed receive or `runWithTimeout()` expires.
- `UnderflowException`: nonblocking receive on an open, empty channel.
- `NonThreadSafeValueError`: a value or closure capture cannot be transferred safely.
- `ConnectionException`: the source context for a queued closure exited before the receiving thread copied it.
