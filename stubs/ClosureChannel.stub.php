<?php

/**
 * @generate-class-entries
 */

namespace pmmp\thread;

/**
 * A channel that transports safe closures for execution in the receiving thread.
 * Closures may capture scalars, arrays containing safe values, enums, and ThreadSafe
 * objects. Other objects, resources, and a non-ThreadSafe bound $this are rejected.
 * Callback arguments can be supplied to run() or runPending() in the receiving thread.
 */
final class ClosureChannel extends ThreadSafe implements \Countable
{
    /** @param int $capacity Maximum queued callbacks, or zero for unbounded. */
    public function __construct(int $capacity = 0) {}

    /** Blocks until the callback is queued, or throws ChannelClosedException. */
    public function send(\Closure $callback) : void {}

    /** Returns false when the queue is full or closed. */
    public function trySend(\Closure $callback) : bool {}

    /** Receives a closure for execution in the calling thread. */
    public function receive(?float $timeout = null) : \Closure {}

    /** Receives immediately, throwing UnderflowException if the queue is empty. */
    public function tryReceive() : \Closure {}

    /** Receives and executes one callback in the calling thread with the given arguments. */
    public function run(mixed ...$args) : mixed {}

    /** Receives and executes one callback, waiting at most the given number of seconds. */
    public function runWithTimeout(?float $timeout = null, mixed ...$args) : mixed {}

    /** Executes queued callbacks with the given arguments and returns the number run. */
    public function runPending(mixed ...$args) : int {}

    public function close() : void {}

    public function isClosed() : bool {}

    public function isClosedAndDrained() : bool {}

    public function count() : int {}

    /**
     * Returns a pollable stream for stream_select() or an event loop read watcher.
     * Leave notification bytes unread and drain callbacks with run()/runPending().
     */
    public function getStream() : mixed {}

    /** Clears a consumed notification and re-signals while callbacks remain queued. */
    public function acknowledge() : void {}
}
