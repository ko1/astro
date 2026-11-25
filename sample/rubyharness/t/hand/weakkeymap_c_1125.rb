# ObjectSpace::WeakKeyMap の API・#hash / #eql? の raise・key の死・map の死・churn（C の表への移行、11/25）
def t(l) = (begin; r = yield; p([l, r]); rescue Exception => e; p([l, e.class, e.message]); end)
WKM = ObjectSpace::WeakKeyMap
m = WKM.new
k1 = "abc".dup; k2 = "abc".dup
t(:set)      { m[k1] = 1 }
t(:get_eql)  { m[k2] }
t(:getkey)   { m.getkey(k2).equal?(k1) }
t(:key?)     { [m.key?(k2), m.key?("zz".dup), m.key?(1)] }
ZKEEP = "zzz".dup
t(:nilval)   { m[ZKEEP] = nil; [m[ZKEEP], m.key?(ZKEEP)] }
t(:update)   { m[k2] = 2; [m[k1], m[k2]] }
t(:delete)   { [m.delete(k1), m.delete(k1), m.delete(k1) { |x| "none #{x}" }] }
t(:inspect)  { m.inspect.sub(/0x\h+/, "0x") }
t(:clear)    { n = WKM.new; a = "a".dup; n[a] = 1; [n.clear.equal?(n), n[a], n.inspect.sub(/0x\h+/, "0x")] }
t(:noncoll)  { [m[1], m[:s], m[nil], m[true], m[1.5], m[2**70], m.key?(:s), m.getkey(1), m.delete(1), m.delete(:s) { :blk }] }
t(:set_int)  { m[1] = 2 }
t(:set_sym)  { m[:s] = 2 }
t(:set_big)  { m[2**70] = 2 }
t(:value_strong) { kk = "vk".dup; m[kk] = Object.new; GC.start; m[kk].class }
class BadHash; def hash = raise("boom hash"); end
t(:hash_raise_set) { m[BadHash.new] = 1 }
t(:hash_raise_get) { m[BadHash.new] }
t(:hash_raise_del) { m.delete(BadHash.new) }
t(:hash_raise_key) { m.key?(BadHash.new) }
class BadEql; def hash = 1; def eql?(o) = raise("boom eql"); end
a = BadEql.new
t(:eql_set)  { m[a] = :a }
t(:eql_self) { m[a] }
t(:eql_raise) { m[BadEql.new] }
t(:eql_raise_set) { m[BadEql.new] = :b }
t(:eql_raise_del) { m.delete(BadEql.new) }
t(:still_ok) { [m[a], m.key?(a)] }
class BigHash; def hash = 2**70; end
bh = BigHash.new
t(:big_hash) { m[bh] = 3; [m[bh], m.key?(BigHash.new)] }
class PrivHash; private def hash = 5; end
ph = PrivHash.new
t(:priv_hash) { m[ph] = 4; m[ph] }
class K
  attr_reader :v
  def initialize(v) = @v = v
  def hash = @v.hash
  def eql?(o) = o.is_a?(K) && @v == o.v
end
k = K.new(1)
t(:user_eql) { m[k] = :a; [m[K.new(1)], m.getkey(K.new(1)).equal?(k), m[K.new(2)]] }
t(:user_eql_set) { m[K.new(1)] = :b; [m[k], m.delete(K.new(1)), m[k]] }
# keys that die between GCs: the kept ones stay, churn does not grow the map without bound
c = WKM.new
keep = []
2000.times { |i| kk = "k#{i}".dup; c[kk] = i; keep << kk if i % 100 == 0 }
GC.start; GC.start
t(:kept) { keep.each_with_index.all? { |kk, i| c[kk] == i * 100 } }
big = 0
6.times { 4000.times { c[Object.new] = 1 }; GC.start
  big = [big, c.inspect[/size=(\d+)/, 1].to_i].max }
t(:churn_bounded) { big < 30000 }
GC.start; GC.start
t(:size_after) { c.inspect[/size=(\d+)/, 1].to_i < 1000 }
t(:kept_after) { keep.all? { |kk| c.key?(kk) } }
# a map that dies while its keys are alive; addresses get reused by later maps
ks = Array.new(100) { Object.new }
30.times { mm = WKM.new; ks.each { |x| mm[x] = 1 } }
GC.start; GC.start
m3 = WKM.new
t(:no_stale)  { ks.none? { |x| m3.key?(x) } }
t(:new_map)   { m3[ks[0]] = :v; [m3[ks[0]], m3.key?(ks[1])] }
t(:many_maps) { r = 200.times.map { |i| mm = WKM.new; mm[ks[i % 100]] = i; mm[ks[i % 100]] }; r.sum }
