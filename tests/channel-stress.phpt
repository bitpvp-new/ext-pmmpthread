--TEST--
Channel preserves messages across repeated producer and consumer cycles
--FILE--
<?php
use pmmp\thread\Channel;
use pmmp\thread\ChannelClosedException;
use pmmp\thread\Thread;
use pmmp\thread\ThreadSafeArray;

class RepeatedChannelProducer extends Thread {
    public function __construct(private Channel $channel, private int $offset) {}

    public function run() : void {
        for ($i = 0; $i < 500; ++$i) {
            $this->channel->send($this->offset + $i);
        }
    }
}

class RepeatedChannelConsumer extends Thread {
    public function __construct(private Channel $channel, private ThreadSafeArray $received) {}

    public function run() : void {
        while (true) {
            try {
                $this->received[] = $this->channel->receive();
            } catch (ChannelClosedException $e) {
                return;
            }
        }
    }
}

$channel = new Channel(64);
$received = new ThreadSafeArray();
$producers = [];
$consumers = [];

for ($i = 0; $i < 4; ++$i) {
    $producers[] = new RepeatedChannelProducer($channel, $i * 500);
    $consumers[] = new RepeatedChannelConsumer($channel, $received);
}
foreach ($consumers as $thread) {
    $thread->start(Thread::INHERIT_NONE);
}
foreach ($producers as $thread) {
    $thread->start(Thread::INHERIT_NONE);
}
foreach ($producers as $thread) {
    $thread->join();
}
$channel->close();
foreach ($consumers as $thread) {
    $thread->join();
}

$count = count($received);
$sum = 0;
foreach ($received as $value) {
    $sum += $value;
}
var_dump($count);
var_dump($sum);
var_dump($channel->isClosedAndDrained());
?>
--EXPECT--
int(2000)
int(1999000)
bool(true)
