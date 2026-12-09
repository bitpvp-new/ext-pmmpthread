--TEST--
Channel transfers supported values in FIFO order
--FILE--
<?php
use pmmp\thread\Channel;
use pmmp\thread\ThreadSafeArray;

$channel = new Channel();
$channel->metadata = "not a message";
$shared = new ThreadSafeArray();
$shared["value"] = 42;
$channel->send("first");
$channel->send(null);
$channel->send($shared);

var_dump(count($channel));
var_dump($channel->receive());
var_dump($channel->receive());
var_dump($channel->receive()["value"]);
var_dump($channel->count());

try {
    $channel->send(new stdClass());
} catch (Throwable $e) {
    echo get_class($e), "\n";
}
?>
--EXPECT--
int(3)
string(5) "first"
NULL
int(42)
int(0)
pmmp\thread\NonThreadSafeValueError
