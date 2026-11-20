# Fiber switches keep each side's state: deep stacks, exceptions crossing, Float math on both sides, many fibers alive,
# an Enumerator's external iteration interleaved with a fiber, and a fiber resumed from inside another.
def deep(n) = n == 0 ? 0.1 : 0.5 + deep(n - 1)
f = Fiber.new do |x|
  a = deep(100)
  y = Fiber.yield(a + x)
  b = (1..50).sum { _1 / 3.0 }
  z = Fiber.yield(b * y)
  raise ArgumentError, "z=#{z}" if z > 2
  :done
end
p f.resume(1.5), f.resume(2), (f.resume(3) rescue [$!.class, $!.message])
e = [1, 2, 3].each_slice(1)
g = Fiber.new { loop { Fiber.yield(e.next.first * 1.1) } }
p 3.times.map { g.resume.round(2) }
outer = Fiber.new do
  inner = Fiber.new { Fiber.yield :in1; :in2 }
  Fiber.yield [inner.resume, 0.1 + 0.2]
  inner.resume
end
p outer.resume, outer.resume, outer.alive?
fs = (1..300).map { |i| Fiber.new { Fiber.yield i * 0.5; i } }
p fs.sum { _1.resume }, fs.sum { _1.resume }
en = Enumerator.new { |y| 5.times { |i| y << i * 1.25 } }
p 5.times.map { en.next }, (en.next rescue $!.class)
t = Thread.new { Fiber.new { Fiber.yield 7.5; 8 }.then { |h| [h.resume, h.resume] } }
p t.value
p 1e300 * 1e10, (0.1 + 0.2).to_s, 2.0**0.5
