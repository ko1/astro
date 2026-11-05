# A keyword call giving every keyword in declared order goes through the method's dense entry (2026-11-05); every other
# shape still binds by name.  Each line is one shape, the same site called with several so the cache refills between them.
class K
  def m(x, k: 1) = x + k
  def two(a, b, k: 10, j: 20) = [a, b, k, j]
  def req(x, k:) = [x, k]
  def dflt(x, k: x * 2, j: k + 1) = [x, k, j]
  def rest(x, k: 1, **o) = [x, k, o]
  def blk(x, k: 1) = yield(x + k)
  def bref(s, k: 1) = (s =~ /(b+)/; [$1, k])
  private def priv(x, k: 1) = x * k
  def call_priv = priv(3, k: 4)
end
class K2 < K
  def m(x, k: 1) = [:sub, super]
end
o = K.new
p o.m(1, k: 2), o.m(1), o.m(1, k: 5)
p o.two(1, 2, k: 3, j: 4), o.two(1, 2, j: 4, k: 3), o.two(1, 2, k: 3), o.two(1, 2)
p o.req(1, k: 2), (o.req(1) rescue $!.message), (o.m(1, z: 2) rescue $!.message)
p o.dflt(1, k: 5, j: 6), o.dflt(1, k: 5), o.dflt(1)
p o.rest(1, k: 2), o.rest(1, k: 2, z: 3)
p o.blk(1, k: 2) { |v| v * 10 }
p o.bref("abbc", k: 3), $1.inspect
p [(o.priv(1, k: 2) rescue $!.class), o.call_priv]
p K2.new.m(1, k: 2)
h = { k: 7 }
p o.m(1, **h), o.m(1, k: h[:k])
p (1..3).map { |i| o.m(i, k: i * 10) }
r = []; 3.times { |i| r << o.m(i, k: i) }; p r
class K
  def m(x, k: 1) = [:redef, x, k]
end
p o.m(1, k: 2)
p [1, 2].first(1), [3, 4].sum { |v| v }
class KS
  def m(x, k: 1) = x + k
  def two(a, k: 1, j: 2) = [a, k, j]
  private def pk(x, k: 3) = x * k
  def run = [m(1, k: 2), m(1), two(1, k: 5, j: 6), two(1, j: 6, k: 5), pk(2, k: 4), pk(2), (0..2).map { |i| m(i, k: i) }]
end
p KS.new.run
# the kwargs fallback shares the site's cache: what it installs there (an attr writer, a class's `self.[]`) is not the dense entry
class AW; attr_accessor :foo; alias set_foo foo=; end
class HK < Hash; def self.[](h) = new.merge!(h); end
aw = AW.new
r = 3.times.map { |i| aw.set_foo(x: i); [aw.foo, HK[a: i], HK[a: i].class] }
p r
