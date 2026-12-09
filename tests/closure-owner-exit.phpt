--TEST--
Closures cannot be copied after their owning thread exits
--FILE--
<?php

class ClosureOwnerThread extends \pmmp\thread\Thread{
	public function __construct(private \pmmp\thread\ThreadSafeArray $queue){}

	public function run() : void{
		$queue = $this->queue;
		$queue["closure"] = static function() : int{
			return 42;
		};
	}
}

class IdleThread extends \pmmp\thread\Thread{
	public function run() : void{}
}

$queue = new \pmmp\thread\ThreadSafeArray();
$thread = new ClosureOwnerThread($queue);
$thread->start(\pmmp\thread\Thread::INHERIT_ALL);
$thread->join();
$replacement = new IdleThread();
$replacement->start(\pmmp\thread\Thread::INHERIT_ALL);
$replacement->join();

try{
	$closure = $queue["closure"];
}catch(\pmmp\thread\ConnectionException $e){
	echo $e->getMessage() . PHP_EOL;
}
?>
--EXPECT--
Cannot copy a Closure after its owning thread has exited
