# NoMethodError#args, Marshal of cloned/weak core objects, Random.urandom sizes.
$stderr = $stdout
p NoMethodError.new("m", :n).args, NoMethodError.new("m", :n, [1]).args
begin; nope(1, 2); rescue NoMethodError => e; p e.args; end
begin; 1.nope; rescue NoMethodError => e; p e.args; end
D = Thread::ConditionVariable.dup
D.class_eval { remove_method :marshal_dump }
D2 = Thread::ConditionVariable.dup
M = Thread::Mutex.dup
[D.new, D2.new, M.new, ObjectSpace::WeakMap.new, ObjectSpace::WeakKeyMap.new].each { |o| p((Marshal.dump(o) rescue $!)) }
p((Random.urandom(-1) rescue $!))
p((Random.urandom(2**64) rescue $!))
p((Random.urandom(nil) rescue $!))
p Random.urandom(1.5).size
p((Random.new.bytes(2**70) rescue $!))
