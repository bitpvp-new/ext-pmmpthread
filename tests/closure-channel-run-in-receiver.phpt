--TEST--
ClosureChannel executes callbacks in the receiving thread
--FILE--
<?php
use pmmp\thread\ChannelClosedException;
use pmmp\thread\ChannelTimeoutException;
use pmmp\thread\ClosureChannel;
use pmmp\thread\Thread;
use pmmp\thread\ThreadSafeArray;

class ChannelTestData extends \pmmp\thread\ThreadSafe {}

class ClosureChannelRunner extends Thread {
    public function __construct(private ClosureChannel $channel, private ChannelTestData $data) {}

    public function run() : void {
        try {
            while (true) {
                $this->channel->run($this->data);
            }
        } catch (ChannelClosedException $e) {
        }
    }
}

$channel = new ClosureChannel();
try {
    $channel->tryReceive();
} catch (\UnderflowException $e) {
    echo "empty\n";
}
$unsafe = new stdClass();
try {
    $channel->send(function() use ($unsafe) : void {});
} catch (\pmmp\thread\NonThreadSafeValueError $e) {
    echo "unsafe\n";
}
try {
    $channel->runWithTimeout(0.001);
} catch (ChannelTimeoutException $e) {
    echo "timeout\n";
}
$results = new ThreadSafeArray();
$data = new ChannelTestData();
$runner = new ClosureChannelRunner($channel, $data);
$runner->start(Thread::INHERIT_NONE);
$channel->send(function(ChannelTestData $data) use ($results) : void {
    $data->foo = "val";
    $results[] = Thread::getCurrentThreadId();
});
$channel->close();
$runner->join();
var_dump($results[0] === $runner->getThreadId());
var_dump($data->foo);
var_dump($channel->isClosedAndDrained());

$localChannel = new ClosureChannel();
$localResults = new ThreadSafeArray();
for ($i = 0; $i < 100; ++$i) {
    $localChannel->send(function(int $value) use ($localResults) : void {
        $localResults[] = $value;
    });
}
var_dump($localChannel->runPending(1));
var_dump(count($localResults));

$returnChannel = new ClosureChannel();
$returnChannel->send(static fn(int $value) : int => $value * 2);
var_dump($returnChannel->run(21));
?>
--EXPECT--
empty
unsafe
timeout
bool(true)
string(3) "val"
bool(true)
int(100)
int(100)
int(42)
