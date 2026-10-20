# Array methods whose element/argument conversions resize the receiver; String#bit_* regions;
# each_line with a long or mutated separator; $/ type checks through an alias; super under refinements
a = [0, nil, nil]; b = [0, 1, nil]; o = Object.new
o.define_singleton_method(:eql?) { |_| b.pop; true }
o.define_singleton_method(:==) { |_| b.pop; true }
a[1] = o
p a.eql?(b), (a[1] = o; b = [0, 1, nil]; a == b)
a = Array.new(3, &:to_s); b = a.dup; o = Object.new
o.define_singleton_method(:eql?) { |_| a.concat(%w[x y]); b.concat(%w[x z]); true }
a[1] = o; p a.eql?(b)

cls = Class.new(Numeric) do
  attr_reader :val
  def initialize(ary, val) = (@ary, @val = ary, val)
  def <=>(o) = val <=> (o.is_a?(self.class) ? o.val : o)
  def to_int = (@ary.clear; val)
  def coerce(o) = [o, val]
end
ary = (1..100).to_a
p ary[Range.new(cls.new(ary, 50), cls.new(ary, 60))]
ary.replace((1..100).to_a)
p ary[Range.new(cls.new(ary, 50), cls.new(ary, 60)).step(2)]
p [1, 2, 3].values_at(1..10, -2..-1, 5..6, 3..2), ([1, 2, 3].values_at(-5..1) rescue $!)
x = (0..20).to_a; r = Object.new
r.define_singleton_method(:begin) { x.clear; 0 }
r.define_singleton_method(:end) { 5 }
r.define_singleton_method(:exclude_end?) { false }
p x.values_at(r)

ary = (1..1000).to_a; n = Object.new
n.define_singleton_method(:to_int) { ary.replace((1..50).to_a); 10 }
g = Object.new; def g.rand(lim) = 49
p((ary.sample(n, random: g) rescue $!))
ary = (1..100).to_a; g2 = Object.new; def g2.rand(lim) = lim - 1
p ary.sample(n, random: g2)

mm = Object.new; def mm.method_missing(*) = nil
p [1, 2].zip(mm)

s = "\x00\x00".b; p s.bit_set(4, 8), s.bit_count, s.bit_count(0, 6), s.bit_count(4..)
s = "\x00\x00".b; p s.bit_set(6..9, lsb_first: false), s.bit_flip(0..), s.bit_clear(0, 3)
p(("\x00".b.bit_set(0, 9) rescue $!), ("\x00".b.bit_set(0..3, 4) rescue $!), ("\x00".b.bit_set(0, -1) rescue $!))
p(("\x00".b.freeze.bit_set(9, 0) rescue $!.class), ("\x00".b.bit_count(0) rescue $!), "\xff".b.bit_count(nil..nil))
shr = Class.new { def initialize(s, v) = (@s, @v = s, v); def to_int = (@s.replace("\xFF".b); @v) }
s = "\x00".b * 8; p((s.bit_set(0, shr.new(s, 64)) rescue $!), s)
s = "\xFF".b * 8; p s.bit_count(0, shr.new(s, 64))

str = "hello" * 4; ob = Object.new
ob.define_singleton_method(:to_str) { str.replace(""); "x" }
p(begin; str[/h.l/] = ob; rescue => e; e; end)
sep = "x" * 100
p "a#{sep}b#{sep}c".lines(sep).size
sep2 = "y" * 1000
p(("a#{sep2}b#{sep2}c".each_line(sep2) { sep2.clear } rescue $!))

alias $sep_1020 $/
p(begin; $sep_1020 = 1; rescue => e; e; end, begin; $; = 2; rescue => e; e; end)

class P1020; def m = [:P]; end
module R1020; refine(P1020) { def m = [:RP, *super] }; end
using R1020
class Q1020 < P1020; def m = [:Q, *super]; end
p Q1020.new.m
module M1020; def m = [:M, *super]; end
class C1020; prepend M1020; def m = [:C]; end
module R1a; refine(M1020) { def m = [:R1, *super] }; end
using R1a
module R2a; refine(M1020) { def m = [:R2, *super] }; end
using R2a
p C1020.new.m
class D1020; def foo = [:d]; end
module N1020; def foo = super << :n; end
D1020.prepend N1020
module R3a; refine(D1020) { def foo = super << :r }; end
using R3a
p D1020.new.foo
