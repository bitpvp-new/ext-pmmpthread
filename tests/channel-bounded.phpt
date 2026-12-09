--TEST--
Bounded Channel applies backpressure and wakes blocked senders
--FILE--
<?php
use pmmp\thread\Channel;
use pmmp\thread\Thread;

class ChannelSender extends Thread {
    public function __construct(private Channel $channel) {}

    public function run() : void {
        $this->channel->send("second");
    }
}

$channel = new Channel(1);
$channel->send("first");
$thread = new ChannelSender($channel);
$thread->start(Thread::INHERIT_NONE);
var_dump($channel->receive());
$thread->join();
var_dump($channel->receive());
var_dump($channel->trySend("third"));
?>
--EXPECT--
string(5) "first"
string(6) "second"
bool(true)
