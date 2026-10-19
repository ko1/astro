# SizedQueue#clear wakes the full-queue pushers; a forked child sees no waiters from the parent's threads
sq = Thread::SizedQueue.new(2)
2.times { sq << 1 }
t1 = Thread.new { sq << 1 }
t2 = Thread.new { sq << 1 }
t3 = Thread.new { Thread.pass; sq.clear }
[t3, t2, t1].each(&:join)
p sq.length

q = Thread::Queue.new
sq2 = Thread::SizedQueue.new(1)
thq = Thread.new { q.pop }
thsq = Thread.new { sq2.pop }
Thread.pass until thq.stop? && thsq.stop?
p [q.num_waiting, sq2.num_waiting]
pid = fork do
  code = q.num_waiting != 0 ? 1 : sq2.num_waiting != 0 ? 2 : 0
  q.push :c; code = 3 if code == 0 && q.pop != :c
  exit!(code)
end
_, s = Process.waitpid2(pid)
p s.exitstatus
q.push :x; sq2.push :y
p [thq.value, thsq.value]
