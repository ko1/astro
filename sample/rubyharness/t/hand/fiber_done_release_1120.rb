# A finished fiber gives its stacks back; the Fiber object keeps answering.
f = Fiber.new { |a| b = Fiber.yield(a + 1); b * 2 }
p f.resume(1), f.alive?, f.resume(10), f.alive?
begin; f.resume; rescue FiberError => e; p e.class, e.message; end
3.times { GC.start }
p f.alive?, f.inspect =~ /terminated/ ? :terminated : f.inspect
begin; f.resume; rescue FiberError => e; p e.message; end
g = Fiber.new { raise ArgumentError, "boom" }
begin; g.resume; rescue ArgumentError => e; p e.message, g.alive?; end
h = Fiber.new { :never }; p h.kill.equal?(h), h.alive?
begin; h.resume; rescue FiberError => e; p e.message; end
# many short fibers, values and nesting intact
tot = 0
3000.times { |i| tot += Fiber.new { |x| Fiber.new { x + i }.resume }.resume(1) }
p tot
e = Enumerator.new { |y| 3.times { y << _1 } }
p e.next, e.next, e.next, (e.next rescue :stop)
fs = 50.times.map { |i| Fiber.new { Fiber.yield i; i * 2 } }
p fs.map(&:resume).sum, fs.map(&:resume).sum, fs.count(&:alive?)
GC.start
p fs.map { _1.alive? }.uniq, Fiber.current.alive?
Fiber[:k] = 1
p Fiber.new { Fiber[:k] = 2; Fiber[:k] }.resume, Fiber[:k]
t = Thread.new { Fiber.new { Thread.current.object_id }.resume == Thread.current.object_id }
p t.value
