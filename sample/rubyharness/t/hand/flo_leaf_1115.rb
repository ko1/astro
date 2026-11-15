# Float + - * and < <= > >= past the two-fixnum path: immediates, heap Floats, mixed Integer, edge values
def ar(a, b) = [a + b, a - b, a * b]
def cm(a, b) = [a < b, a <= b, a > b, a >= b]

vals = [0.0, -0.0, 0.5, -0.25, 1.5, 3.0e-300, 1.0e300, -1.0e300, 1.0e-320, Float::INFINITY, -Float::INFINITY, Float::NAN,
        Float::MAX, Float::MIN, Float::EPSILON, 0, 1, -1, 7, 2**53, 2**53 + 1, -(2**53) - 1, 2**62 - 1, -(2**62), 2**64, -(2**70)]
vals.each do |a|
  vals.each do |b|
    r = ar(a, b)
    p [a, b, r.map { |x| x.is_a?(Float) && x.nan? ? :nan : x }, r.map { |x| x.class }, r.map { |x| x.is_a?(Float) && x == 0 ? 1.0 / x : nil }]
    p cm(a, b)
  end
end

# results leaving the immediate range and coming back
x = 1.0e200
p x * x, x * x - x * x == 0, (x * 1.0e-200), 1.0e-200 * 1.0e-200, -1.0e-200 * 1.0e-200, 0.0 * -1.0, 0.0 + -0.0, -0.0 + -0.0, 0.0 - 0.0

# exact Integer / Float comparison (not through a double)
big = 2**53
p big + 1 > big.to_f, big.to_f < big + 1, big.to_f >= big + 1, big + 1 <= big.to_f, 9007199254740993 > 9007199254740992.0

# loops as matmul / nbody use them
s = 0.0
i = 0
while i < 1000
  s += i * 0.5
  s -= 0.25 * i
  s = s * 1.0001
  i += 1
end
p s
a = Array.new(50) { |k| k / 7.0 }
t = 0.0
a.each { |v| t += v * v if v < 3.5 }
p t

# other receivers still reach their own methods
p "a" + "b", [1] + [2], [1, 2] - [2], "ab" * 2, [0] * 3, "a" < "b", "b" <= "a", 3r + 0.5, 1.5 + 2r, 2i * 1.5, 1.5 * 2i
class V
  attr_reader :v
  def initialize(v) = @v = v
  def +(o) = V.new(@v + (o.is_a?(V) ? o.v : o))
  def <(o) = @v < (o.is_a?(V) ? o.v : o)
  def coerce(n) = [V.new(n), self]
end
p (V.new(1.5) + 2.5).v, (V.new(1.5) + V.new(1)).v, V.new(1.5) < 2.5, V.new(2.5) < V.new(1.5), (1.5 + V.new(2)).v
begin
  1.5 + "x"
rescue TypeError => e
  p e.class, e.message
end
begin
  1.5 < "x"
rescue ArgumentError => e
  p e.class, e.message
end
begin
  1.5 * nil
rescue TypeError => e
  p e.class, e.message
end

# `@x += v` / `@x -= v` with Floats: immediates in place, results leaving the immediate range, a frozen receiver, other kinds
class Acc
  attr_reader :x, :y, :n
  def initialize(x) = (@x = x; @y = 0.0; @n = 0)
  def add(v) = @x += v
  def sub(v) = @x -= v
  def step(v) = (@y += v * 0.5; @y -= 0.125; @n += 1; @n -= 0.5; @n += 0.5)
end
acc = Acc.new(1.5)
p acc.add(2.25), acc.sub(0.5), acc.add(1), acc.sub(2), acc.x, acc.add(1.0e300), acc.add(1.0e300), acc.sub(1.0e300), acc.x
acc2 = Acc.new(1.0e308)
p acc2.add(1.0e308), acc2.x, acc2.sub(Float::INFINITY), acc2.x, acc2.add(1.0).nan?
acc3 = Acc.new(0.0)
p acc3.add(-0.0), 1.0 / acc3.x, acc3.sub(0.0), 1.0 / acc3.x, Acc.new(-0.0).add(-0.0).then { |z| 1.0 / z }
acc4 = Acc.new(3)
p acc4.add(0.5), acc4.x.class, acc4.sub(1), Acc.new(2**62).add(0.5), Acc.new(2**70).add(0.5), Acc.new(1.5).add(2**70), Acc.new(1.5).add(3r), Acc.new("a").add("b")
200.times { |k| acc.step(k) }
p acc.y, acc.n, acc.n.class
fz = Acc.new(1.5).freeze
begin
  fz.add(1.0)
rescue FrozenError => e
  p e.class, fz.x
end
begin
  Acc.new(1.5).add(nil)
rescue TypeError => e
  p e.class
end
class Acc2 < Acc; def initialize(x) = (@pad = 1; super); end   # another shape through the same sites
p Acc2.new(0.5).add(0.25), Acc.new(0.5).add(0.25), Acc2.new(0.5).sub(1), Acc2.new(1.5).instance_variables

# a redefined Float operator takes over
class Float
  alias_method :orig_plus, :+
  def +(o) = orig_plus(o).orig_plus(100.0)
  alias_method :orig_lt, :<
  def <(o) = :lt
end
p 1.5 + 2.5, 1.5 + 2, 1.5 < 2.5, 2.5 * 2.0, 1 + 2
p Acc.new(1.5).add(2.5), Acc.new(1.5).sub(0.5), Acc.new(1).add(2)
