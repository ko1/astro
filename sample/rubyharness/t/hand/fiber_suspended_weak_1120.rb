# A fiber that is not running lives with its Fiber object: kept ones keep their stack (locals, blocks, ensure state)
# across GCs; dropped ones go without disturbing the others.
keep = 40.times.map { |i| Fiber.new { |a| s = "local#{i}"; arr = [a, i]; b = Fiber.yield(s); c = Fiber.yield([arr, b]); [s, arr, b, c] } }
first = keep.map.with_index { |f, i| f.resume(i * 10) }
5000.times { |i| Fiber.new { Fiber.yield i; :never }.resume; Fiber.new { :unstarted } }   # dropped: suspended and never started
3.times { GC.start; Array.new(30_000) { "g" * 12 } }
second = keep.map.with_index { |f, i| f.resume("b#{i}") }
GC.start
third = keep.map.with_index { |f, i| f.resume(:c) }
p first.first(2), second.first(2), third.first(2), third.last, keep.map(&:alive?).uniq
# nested: a kept fiber holds another suspended fiber only on its own stack
outer = Fiber.new { inner = Fiber.new { Fiber.yield :i1; :i2 }; x = inner.resume; Fiber.yield x; inner.resume }
p outer.resume
4.times { GC.start; Array.new(10_000) { [1, 2] } }
p outer.resume, outer.alive?
# a fiber referenced only from its own closure is collectable; one kept in a Hash value is not
h = {}
200.times { |i| f = Fiber.new { Fiber.yield f; i }; f.resume; h[i] = f if i % 50 == 0 }
GC.start
p h.values.map(&:resume), h.values.map(&:alive?)
# created but never resumed, kept: still startable after GCs
late = Fiber.new { |v| v * 2 }
3.times { GC.start }
p late.resume(21), late.alive?
e = [10, 20, 30].each
p e.next; GC.start; p e.next, e.peek
t = Thread.new { f = Fiber.new { Fiber.yield 1; 2 }; a = f.resume; GC.start; [a, f.resume] }
p t.value
p :done
