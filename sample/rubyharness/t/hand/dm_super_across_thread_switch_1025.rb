# `super` in a define_method'd body that switched threads / fibers reaches its own parent (minitest's parallel reporter)
class Rep; def record(r) = [:base, r]; end
class Other; def record(r) = [:other, r]; end
o = Rep.new
q = Queue.new
o.extend Module.new { define_method(:record) { |r| Thread.pass; q << 1; sleep 0.01; [:ext, super(r)] } }
x = Other.new
x.extend Module.new { define_method(:record) { |r| sleep 0.005; [:x, super(r)] } }
ts = 4.times.map { |i| Thread.new { i.even? ? o.record(i) : x.record(i) } }
p ts.map(&:value)
class FA; def m = :fa; end
class FB; def m = :fb; end
fa = FA.new; fa.extend Module.new { define_method(:m) { Fiber.yield 1; [:a, super()] } }
fb = FB.new; fb.extend Module.new { define_method(:m) { [:b, super()] } }
f = Fiber.new { fa.m }
f.resume
p fb.m, f.resume
