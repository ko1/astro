# a send site under `using` remembers "no refinement for this class" (EXPERIMENT REFIC): what must still get through
class A
  attr_reader :v
  attr_writer :v
  def initialize(v) = @v = v
  def twice = @v * 2
  def name = "A#{@v}"
  def opt(a, b = 10) = a + b
  def kw(a, k: 1) = a + k
  def blk = yield(@v)
  def to_s = "a(#{@v})"
end
class B < A
  def twice = @v * 20
end
class C
  def twice = :c
  def v = :cv
end

module R
  refine(Integer) do
    def twice = self * 200
    def v = :int_v
  end
  refine(B) do
    def name = "refined B#{@v}"
  end
  refine(Enumerable) do
    def twice = :enum
  end
end

module Late
  refine(String) { def shout = upcase }
end

class D
  attr_reader :st
  attr_accessor :w
  def initialize(st = 5) = (@st = st; @w = 1)
  def helper(x) = x + 1
  def opt2(a, b = 2) = a * b
  def priv = :priv
  private :priv
end
class E < D
  def helper(x) = x + 1000
end
module R
  refine(D) { def other = :other }
end

using R

def call_twice(o) = o.twice
def call_v(o) = o.v
def call_name(o) = o.name
def call_size(o) = o.size
def call_kind(o) = o.kind_of?(A)
def call_opt(o) = o.opt(1)
def call_kw(o) = o.kw(1, k: 5)
def call_to_s(o) = o.to_s
def call_set(o, x) = (o.v = x)

a = A.new(3); b = B.new(4); c = C.new
objs = [a, a, b, a, 5, a, [1], c, { 1 => 2 }, b, a, 7, a]

# one site, many classes: the plain answer for A must not hide Integer's / Enumerable's refinement
p objs.map { |o| call_twice(o) }
p objs.map { |o| call_twice(o) }
p [a, a, 5, a, c, a, b].map { |o| call_v(o) }
p [a, a, b, b, a, b].map { |o| call_name(o) }
p [[1, 2], "abc", [3], { a: 1 }, [1]].map { |o| call_size(o) }
p [a, b, c, 1, a, a].map { |o| call_kind(o) }
p [a, a, b].map { |o| call_opt(o) }
p [a, a, b].map { |o| call_kw(o) }
p [a, b, 1, a, :s, a].map { |o| call_to_s(o) }
3.times { |i| call_set(a, i + 10) }
p a.v

# the cached method is redefined
3.times { call_twice(a) }
class A; def twice = @v * 3; end
p call_twice(a), call_twice(b)

# a singleton method on a cached class's instance
s = A.new(1)
3.times { call_twice(s) }
def s.twice = :single
p call_twice(s), call_twice(a)

# a module included after the site cached
module Tw; def name = "Tw"; end
3.times { call_name(a) }
class C; include Tw; end
class A; prepend Tw; end
p call_name(a), call_name(c), call_name(b)

# the cached method goes private / is removed / is undefined
class P1; def m = 1; end
def call_m(o) = o.m
o = P1.new
3.times { call_m(o) }
class P1; private :m; end
p((call_m(o) rescue $!.class))
class P1; public :m; end
p call_m(o)
class P1; remove_method :m; def method_missing(n, *) = [:mm, n]; def respond_to_missing?(*) = true; end
p call_m(o)
class P1; def m = 2; end
p call_m(o)
class P1; undef_method :m; end
p call_m(o)

# a refinement method added, after the site cached, to a module already in use
3.times { call_to_s(a) }
module R
  refine(A) { def to_s = "refined a" }
end
p call_to_s(a), call_to_s(b), "#{a}"

# frozen receivers, nil / true / Symbol / Float receivers, a class as the receiver
def call_frozen(o) = o.frozen?
def call_nil(o) = o.nil?
def call_new(k, *a) = k.new(*a)
def call_cname(k) = k.name
p [a, 1, :s, nil, "x".freeze, [], 1.5, a].map { |x| call_frozen(x) }
p [a, nil, 1, nil, a].map { |x| call_nil(x) }
p [A, B, A, A].map { |k| call_new(k, 9).twice }
p [A, B, C, Integer, A, R].map { |k| call_cname(k) }

# send / public_send / method / respond_to? at a refined site
p [a, 5, a, b].map { |x| x.send(:twice) }
p [a, 5, a].map { |x| x.public_send(:twice) }
p [a, a].map { |x| x.respond_to?(:twice) }
p [a, a].map { |x| x.method(:twice).call }

# blocks and procs written under the refinement, run elsewhere
blk = ->(x) { x.twice }
def run(pr, x) = pr.(x)
p [a, 5, a, b, a].map { |x| run(blk, x) }
p [a, 5, a].map(&:twice)
p a.blk { |x| x.twice }

# a method defined before the next `using` keeps its own set; one defined after sees both
using Late
def after(x) = x.shout
p after("abc"), call_twice(5), call_twice(a)
p(("abc".then { |x| call_size(x) }))

# a site that sees the same class a great many times
t = 0
20_000.times { |i| t += call_v(a) + (i % 1000 == 0 ? call_v(5).size : 0) }
p t

# a method added, after the site cached, to a refinement that was already active for the class
3.times { call_twice(b) }
p call_twice(b)
module R
  refine(B) { def twice = :refined_twice }
end
p call_twice(b), call_twice(a), call_twice(B.new(1))
module R
  refine(Integer) { def size = :refined_size }
end
p call_size(1), call_size([1])

# implicit-self calls under the refinement: self's own reader / method, cached the same way
class D
  def run(n) = (s = 0; n.times { s += st + helper(1) + opt2(3) + other.size + (priv == :priv ? 1 : 0) }; s)
  def run_w(x) = (self.w = x; w)
  def run_mm = (zork(1) rescue $!.class)
end
d = D.new; e = E.new(7)
p d.run(3), e.run(3), d.run(2), d.run_w(9), d.run_mm
class D; def helper(x) = x + 2; end
p d.run(2), e.run(2)
def d.st = 50
p d.run(2), D.new.run(2)
module R
  refine(D) { def helper(x) = x + 5000 }
end
p d.run(1), e.run(1), D.new.run(1)
class D; def method_missing(n, *a) = [n, a]; def respond_to_missing?(*) = true; end
p d.run_mm
class D; private :helper; end
p D.new.run(1)
class D; remove_method :opt2; def opt2(a, b = 3) = a * b; end
p D.new.run(1)
