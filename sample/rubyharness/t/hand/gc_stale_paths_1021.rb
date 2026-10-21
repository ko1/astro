# Paths the 2026-10-21 CodeQL widening found: a value held in a C local across a
# callback that runs Ruby.  GC.start inside the callback moves everything.

class K
  attr_reader :n
  def initialize(n) = @n = n
  def hash = (GC.start; @n.hash)
  def eql?(o) = o.is_a?(K) && o.n == @n
end
h1 = { K.new(1) => "a" * 40, K.new(2) => [1, 2, 3] }
h2 = { K.new(1) => "a" * 40, K.new(2) => [1, 2, 3] }
p h1 == h2, h1.eql?(h2)

class Cmp
  include Comparable
  attr_reader :v
  def initialize(v) = @v = v
  def <=>(o) = (GC.start; @v <=> o.v)
end
r = Range.new(Cmp.new(1), Cmp.new(5))
p r.begin.v, r.end.v

a = (1..20).map { |i| "s#{i}" * 3 }
p a.bsearch { |x| GC.start; x >= "s1" }

class Idx
  attr_reader :i
  def initialize(i) = @i = i
  def to_int = (GC.start; @i)
  def <=>(o) = @i <=> o.i
end
s = "hello world" * 3
p s[Idx.new(2), Idx.new(5)]
b = [1, 2, 3, 4, 5, 6]
b[Idx.new(1)..Idx.new(3)] = [:x]
p b
p [1, 2, 3, 4].rotate(Idx.new(1)), [1, 2, 3].fill(:z, Idx.new(1), Idx.new(1))
p (1..10).first(Idx.new(3))

class Tos
  def to_str = (GC.start; ",")
end
p "a,b,c".split(Tos.new)
p format("%s|%s", "é" * 3, Object.new.then { |o| def o.to_s = (GC.start; "x"); o })

p Complex(0, 1) ** (2**64 + 1)

def m(a: [], **r) = [a, r.keys.sort]
pr = proc { |a: (GC.start; []), **r| [a, r.keys.sort] }
p pr.call(b: 1, c: 2), m(b: 1)

S = Struct.new(:x, :y)
p S.new(1, 2).deconstruct_keys([Idx.new(0), Idx.new(1)]).map { |k, v| [k.i, v] }
p [[1, 2]] * Tos.new
