# A finished thread's bookkeeping goes once its Thread object is gone; a kept Thread keeps answering, and what named
# the dead thread (a Mutex it held, a fiber it made) behaves as before.
kept = 30.times.map { |i| Thread.new(i) { |x| Thread.current[:k] = x; Thread.current.name = "t#{x}"; x * 2 } }
kept.each(&:join)
5000.times { Thread.new { :gone }.join }
4.times { GC.start; Array.new(20_000) { "g" * 8 } }
p kept.map(&:value).sum, kept.map { _1[:k] }.sum, kept.last.name, kept.map(&:alive?).uniq, kept.map(&:status).uniq
p kept.first.join.equal?(kept.first), Thread.list.size, Thread.main.alive?

# a Mutex locked by a thread that died counts as unlocked
m = Mutex.new
Thread.new { m.lock; :held }.join
3.times { GC.start; Array.new(5000) { [1] } }
p m.locked?, m.try_lock, m.owned?, m.unlock.equal?(m), m.locked?
ms = 200.times.map { mm = Mutex.new; Thread.new { mm.lock }.join; mm }
GC.start
p ms.count(&:locked?), ms.count(&:try_lock), ms.count(&:owned?)

# a fiber made in a thread that died cannot be resumed from another thread
f = Thread.new { Fiber.new { Fiber.yield 1; 2 } }.value
4.times { GC.start; Array.new(5000) { "x" } }
begin; p f.resume; rescue FiberError => e; p e.class; end
g = Thread.new { fb = Fiber.new { Fiber.yield 1; 2 }; fb.resume; fb }.value
GC.start
begin; g.resume; rescue FiberError => e; p e.class; end

# exceptions, kill, report
Thread.report_on_exception = false
t = Thread.new { raise ArgumentError, "boom" }
begin; t.join; rescue ArgumentError => e; p e.message; end
3.times { GC.start }
begin; t.value; rescue ArgumentError => e; p e.message, t.status; end
k = Thread.new { sleep }; sleep 0.05; k.kill; k.join; GC.start; p k.alive?, k.status, k.value
r = 300.times.map { |i| Thread.new { Thread.current.object_id }.value }.uniq.size
p r > 0
q = Queue.new; ws = 20.times.map { |i| Thread.new { q << i } }; ws.each(&:join); ws = nil; GC.start
p q.size, 20.times.map { q.pop }.sort == (0...20).to_a
tg = ThreadGroup.new; th = Thread.new { sleep 0.02 }; tg.add(th); th.join; GC.start; p tg.list.size
p :done
