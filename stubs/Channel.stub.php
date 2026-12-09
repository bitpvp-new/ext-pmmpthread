<?php

/**
 * @generate-class-entries
 */

namespace pmmp\thread;

/**
 * A bounded or unbounded, blocking, thread-safe message channel.
 *
 * A capacity of zero creates an unbounded channel. Values follow the same transfer
 * rules as ThreadSafeArray: scalar values, enums, closures with safe captures,
 * ThreadSafe objects, and supported Socket values can be sent. Convert PHP arrays
 * to ThreadSafeArray before sending them. Other objects and resources are rejected.
 *
 * @strict-properties
 */
final class Channel extends ThreadSafe implements \Countable
{
    /**
     * @param int $capacity Maximum queued values, or zero for unbounded.
     */
    public function __construct(int $capacity = 0) {}

    /** Blocks until the value is queued, or throws ChannelClosedException. */
    public function send(mixed $value) : void {}

    /** Queues the value if space is available; returns false if full or closed. */
    public function trySend(mixed $value) : bool {}

    /**
     * Receives the next value. A null timeout waits indefinitely; otherwise it is
     * a relative timeout in seconds. Throws ChannelTimeoutException on timeout and
     * ChannelClosedException after the channel is closed and drained.
     */
    public function receive(?float $timeout = null) : mixed {}

    /**
     * Receives immediately. Throws UnderflowException if empty and open, or
     * ChannelClosedException if closed and drained.
     */
    public function tryReceive() : mixed {}

    /** Closes the channel and wakes all blocked senders and receivers. */
    public function close() : void {}

    public function isClosed() : bool {}

    /** Returns true when closed and all queued values have been consumed. */
    public function isClosedAndDrained() : bool {}

    public function count() : int {}

    /**
     * Returns a pollable stream for stream_select() or an event loop read watcher.
     * Leave notification bytes unread and drain messages with receive(). If bytes are
     * read directly from the stream, call acknowledge() after processing the channel.
     */
    public function getStream() : mixed {}

    /** Clears a consumed notification and re-signals while messages remain queued. */
    public function acknowledge() : void {}
}
