--TEST--
Channel exposes a pollable stream with an acknowledge protocol
--FILE--
<?php
use pmmp\thread\Channel;
use pmmp\thread\ChannelClosedException;

function channelStreamIsReadable($stream, int $seconds = 0) : bool {
    $read = [$stream];
    $write = [];
    $except = [];
    return stream_select($read, $write, $except, $seconds, 0) === 1;
}

$channel = new Channel();
$stream = $channel->getStream();
var_dump(channelStreamIsReadable($stream));

$channel->send("first");
var_dump(channelStreamIsReadable($stream, 1));
var_dump($channel->receive());
var_dump(channelStreamIsReadable($stream));

$channel->send("second");
var_dump(channelStreamIsReadable($stream, 1));
var_dump(strlen(fread($stream, 1)));
$channel->acknowledge();
var_dump(channelStreamIsReadable($stream));
var_dump($channel->receive());
var_dump(channelStreamIsReadable($stream));

$channel->close();
var_dump(channelStreamIsReadable($stream, 1));
try {
    $channel->tryReceive();
} catch (ChannelClosedException $e) {
}
var_dump(channelStreamIsReadable($stream));
fclose($stream);
?>
--EXPECT--
bool(false)
bool(true)
string(5) "first"
bool(false)
bool(true)
int(1)
bool(true)
string(6) "second"
bool(false)
bool(true)
bool(false)
