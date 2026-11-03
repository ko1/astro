# A GC keeps the inline caches (2026-11-03): a cached class that moved is followed, one that died empties the cache,
# so a new class allocated where it was never takes its entry.  vs ruby.  (A build without the emptying still passes:
# the dead entries occur (808 here) but no class landed on a dead address; the output checks the forwarding only.)
def call_f(o) = o.f
def call_g(o) = o.g(1)
r = []
40.times do |i|
  k = Class.new { define_method(:f) { i }; def g(x) = x + 100 }
  o = k.new
  r << call_f(o) << call_g(o)
  s = Object.new
  s.define_singleton_method(:f) { -i }
  def s.g(x) = x - 100
  r << call_f(s) << call_g(s)
  GC.start if i % 7 == 0
end
p r.sum, r.size, r.first(8)
class Keep; def f = :keep; def g(x) = [:g, x]; def self.cm = :cm; end
ks = Array.new(5) { Keep.new }
ks.each { |o| call_f(o) }
GC.start
p ks.map { |o| call_f(o) }.uniq, call_g(ks[0]), Keep.cm
junk = Array.new(2000) { |j| Class.new { define_method(:f) { j } }.new }
p junk.each_with_index.count { |o, j| call_f(o) == j }
junk = nil
GC.start
p call_f(Keep.new), Keep.cm, (case Keep.new when Keep then :yes end)
# subclasses that define nothing (no flush by name): a dead one's address taken by a sibling of the other parent
class HP; def h = :p; end
class HQ; def h = :q; end
def call_h(o) = o.h
bad = 0
400.times do |i|
  par = i.even? ? HP : HQ
  o = Class.new(par).new
  bad += 1 if call_h(o) != (i.even? ? :p : :q)
  o = nil
  GC.start if i % 2 == 1
end
p bad
class Keep; def f = :redef; end
GC.start
p call_f(ks[1])
