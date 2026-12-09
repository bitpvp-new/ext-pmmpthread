--TEST--
Channel timeout and close semantics
--FILE--
<?php
use pmmp\thread\Channel;
use pmmp\thread\ChannelClosedException;
use pmmp\thread\ChannelTimeoutException;

$channel = new Channel(1);
try {
    $channel->receive(0.001);
} catch (ChannelTimeoutException $e) {
    echo "timeout\n";
}

$channel->send("queued");
$channel->close();
var_dump($channel->isClosed());
var_dump($channel->isClosedAndDrained());
var_dump($channel->receive());
var_dump($channel->isClosedAndDrained());
var_dump($channel->trySend("rejected"));

try {
    $channel->receive();
} catch (ChannelClosedException $e) {
    echo "closed\n";
}
?>
--EXPECT--
timeout
bool(true)
bool(false)
string(6) "queued"
bool(true)
bool(false)
closed
