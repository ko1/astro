# Exception#full_message numbers order: :bottom lines; Mutex#sleep / ConditionVariable#wait answer nil on a timeout
# (Monitor's cond.wait false); a ConditionVariable can't be dup'd
require "monitor"
def r1020(n) = n == 0 ? raise("x") : r1020(n - 1)
begin; r1020(11); rescue => e; puts e.full_message(highlight: false, order: :bottom); end
begin; r1020(2); rescue => e; puts e.full_message(highlight: false, order: :bottom), e.full_message(highlight: false); end

m = Thread::Mutex.new; cv = Thread::ConditionVariable.new
p m.synchronize { cv.wait(m, 0.01) }, m.synchronize { m.sleep(0.01) }
t = Thread.new { m.synchronize { cv.wait(m, 5) } }; sleep 0.1; m.synchronize { cv.signal }; p t.value.class   # whole seconds slept
p((cv.dup rescue $!.message), (cv.clone rescue $!.class))
mo = Monitor.new; c = mo.new_cond; p mo.synchronize { c.wait(0.01) }
t = Thread.new { mo.synchronize { c.wait(5) } }; sleep 0.1; mo.synchronize { c.signal }; p t.value
q = Thread::Queue.new; p q.pop(timeout: 0.01)
sq = Thread::SizedQueue.new(1); sq << 1; p sq.push(2, timeout: 0.01)
