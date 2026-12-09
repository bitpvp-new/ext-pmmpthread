--TEST--
Closures with non-thread-safe captured values are rejected
--FILE--
<?php

$array = new \pmmp\thread\ThreadSafeArray();
$object = new stdClass();
$nested = ["value" => ["object" => $object]];

try{
	$array["direct"] = static function() use ($object) : void{};
}catch(\pmmp\thread\NonThreadSafeValueError $e){
	echo $e->getMessage() . PHP_EOL;
}

try{
	$array["nested"] = static function() use ($nested) : void{};
}catch(\pmmp\thread\NonThreadSafeValueError $e){
	echo $e->getMessage() . PHP_EOL;
}
?>
--EXPECT--
Closure captures non-thread-safe value of type stdClass
Closure captures non-thread-safe value of type stdClass
