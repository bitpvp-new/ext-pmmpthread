--TEST--
Closing Channel wakes a blocked receiver
--FILE--
<?php
use pmmp\thread\Channel;
use pmmp\thread\ChannelClosedException;
use pmmp\thread\Thread;
use pmmp\thread\ThreadSafeArray;

class ChannelReceiver extends Thread {
    public function __construct(private Channel $channel, private ThreadSafeArray $result) {}

    public function run() : void {
        try {
            $this->channel->receive();
        } catch (ChannelClosedException $e) {
            $this->result[] = "closed";
        }
    }
}

$channel = new Channel();
$result = new ThreadSafeArray();
$thread = new ChannelReceiver($channel, $result);
$thread->start(Thread::INHERIT_NONE);
$channel->close();
$thread->join();
var_dump($result[0]);
?>
--EXPECT--
string(6) "closed"
