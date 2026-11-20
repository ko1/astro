# A finished / dropped fiber's stacks are handed to the next fiber or thread: nothing of the old one shows, and the
# native stack's guard works again after a SystemStackError used it up.
def deep(n) = n == 0 ? 0 : 1 + deep(n - 1)
r = []
200.times do |i|
  f = Fiber.new { |x| a = [x, i]; b = deep(50 + i % 40); Fiber.yield a; [b, x] }
  r << f.resume(i) << f.resume
end
p r.size, r.first(4), r.last(2)
# overflow inside a fiber, then reuse its stacks
3.times do |k|
  f = Fiber.new { begin; deep(10_000_000); rescue SystemStackError; :sse; end }
  p f.resume
  g = Fiber.new { deep(300) }
  p g.resume
end
3.times do
  t = Thread.new { begin; deep(10_000_000); rescue SystemStackError; :sse_thread; end }
  p t.value
  p Fiber.new { deep(200) }.resume, Thread.new { deep(200) }.value
end
# suspended fibers dropped, then their stacks reused
100.times { Fiber.new { Fiber.yield 1; 2 }.resume }
GC.start
p (1..50).map { |i| Fiber.new { |v| v * 2 }.resume(i) }.sum
e = [1, 2, 3].each
p 20.times.map { x = e.next; e.rewind; x }.uniq
p Enumerator.new { |y| 5.times { y << _1 } }.lazy.map { _1 + 1 }.first(3)
# many alive at once (more than the kept sets)
fs = (0...40).map { |i| Fiber.new { Fiber.yield i; i * 10 } }
p fs.map(&:resume).sum, fs.map(&:resume).sum, fs.map(&:alive?).uniq
