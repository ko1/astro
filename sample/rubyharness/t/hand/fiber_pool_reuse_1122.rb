# many suspended fibers freed by one GC: their stacks are reused by the next ones (pool = KORB_FIBER_GC_EVERY)
p RUBY_PATCHLEVEL
h = {a: 1, b: 2}
s = 0
10000.times { |i| e = h.each; s += e.next[1]; s += e.next[1] if i.even? }
p s
GC.start
es = 5000.times.map { |i| Enumerator.new { |y| y << i; y << i * 2 } }
p es.sum { _1.next }, es.first(3).map(&:next)
th = 4.times.map { |k| Thread.new { 2000.times.sum { |i| [i, k].each.next } } }
p th.map(&:value)
f = Fiber.new { |x| loop { x = Fiber.yield(x * 2) } }
p 3.times.map { f.resume(_1) }
