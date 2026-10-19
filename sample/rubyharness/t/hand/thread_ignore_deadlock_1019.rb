# Thread.ignore_deadlock = true waits for a signal instead of `fatal`; Queue#push works in a trap
p Thread.ignore_deadlock
q = Thread::Queue.new
trap(:INT) { q.push :sig }
Thread.ignore_deadlock = true
pid = spawn("sh", "-c", "sleep 0.3; kill -INT #{$$}")
p q.pop
Process.wait(pid)
Thread.ignore_deadlock = false
begin
  Thread::Queue.new.pop
rescue Exception => e
  p e.class
end
