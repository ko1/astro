# a large slice shares its source's elements until either side is written (EXPERIMENT ARYSHARE)
N = 3000
def src = Array.new(N) { |i| i }
def sig(a) = [a.size, a[0], a[1], a[a.size / 2], a[-2], a[-1], a.frozen?, a.sum { |x| x.is_a?(Integer) ? x : x.to_s.size }]

SLICES = {
  tail:   ->(a) { a[10..-1] },
  tail2:  ->(a) { a[10..] },
  mid:    ->(a) { a[5, N - 20] },
  head:   ->(a) { a[0, N - 3] },
  whole:  ->(a) { a[0..-1] },
  drop:   ->(a) { a.drop(7) },
  take:   ->(a) { a.take(N - 9) },
  first:  ->(a) { a.first(N - 1) },
  last:   ->(a) { a.last(N - 2) },
  slice:  ->(a) { a.slice(3..-4) },
  vals:   ->(a) { a.values_at(4..-1) },
}

MUTS = {
  push:      ->(x) { x.push(:p) },
  shl:       ->(x) { x << :s },
  aset:      ->(x) { x[3] = :a },
  aset_neg:  ->(x) { x[-1] = :an },
  aset_far:  ->(x) { x[x.size + 2] = :far },
  aset_rng:  ->(x) { x[2..4] = [:r1, :r2] },
  aset_len:  ->(x) { x[1, 0] = [:i1, :i2, :i3] },
  pop:       ->(x) { x.pop },
  pop_n:     ->(x) { x.pop(3) },
  shift:     ->(x) { x.shift },
  shift_n:   ->(x) { x.shift(2) },
  unshift:   ->(x) { x.unshift(:u) },
  insert:    ->(x) { x.insert(5, :ins) },
  delete_at: ->(x) { x.delete_at(4) },
  delete:    ->(x) { x.delete(20) },
  delete_if: ->(x) { x.delete_if { |v| v.is_a?(Integer) && v % 7 == 0 } },
  reject_b:  ->(x) { x.reject! { |v| v % 5 == 0 } },
  select_b:  ->(x) { x.select! { |v| v % 3 != 0 } },
  keep_if:   ->(x) { x.keep_if { |v| v.odd? } },
  map_b:     ->(x) { x.map! { |v| v + 1 } },
  collect_b: ->(x) { x.collect! { |v| v * 2 } },
  reverse_b: ->(x) { x.reverse! },
  rotate_b:  ->(x) { x.rotate!(3) },
  sort_b:    ->(x) { x.sort! { |p, q| q <=> p } },
  sort_by_b: ->(x) { x.sort_by! { |v| -v } },
  shuffle_b: ->(x) { x.shuffle!(random: Random.new(1)) },
  uniq_b:    ->(x) { x[1] = x[0]; x.uniq! },
  compact_b: ->(x) { x[2] = nil; x.compact! },
  flatten_b: ->(x) { x[2] = [:f, [:g]]; x.flatten! },
  fill:      ->(x) { x.fill(:z, 2, 3) },
  fill_blk:  ->(x) { x.fill(1, 2) { |i| -i } },
  clear:     ->(x) { x.clear },
  replace:   ->(x) { x.replace([1, 2, 3]) },
  concat:    ->(x) { x.concat([:c1, :c2]) },
  append:    ->(x) { x.append(:ap, :aq) },
  prepend:   ->(x) { x.prepend(:pp) },
  slice_b:   ->(x) { x.slice!(2, 3) },
  slice_br:  ->(x) { x.slice!(1..2) },
  swap:      ->(x) { x[0], x[1] = x[1], x[0] },
  op_asgn:   ->(x) { x[6] += 100 },
  freeze:    ->(x) { x.freeze },
  each_wr:   ->(x) { x.each_with_index { |_, i| x[i] = 0 if i < 3 } },
  bsearch:   ->(x) { x.bsearch { |v| v >= 50 } },
  pack_dup:  ->(x) { x.dup << :d },
  mult_asgn: ->(x) { x[0], *x[1..2] = :m0, :m1, :m2 rescue x[0] = :m0 },
  itself_w:  ->(x) { x.instance_variable_set(:@iv, 1) },
  extend:    ->(x) { x.extend(Comparable) },
  sing:      ->(x) { def x.zz = 1; x.zz },
  step_del:  ->(x) { x.delete_at(0) while x.size > 2990 },
  zip_store: ->(x) { x.sort!; x.push(1) },
}

SLICES.each do |sn, sl|
  MUTS.each do |mn, mu|
    [0, 1].each do |side|          # 0: write the source, 1: write the slice
      a = src
      b = sl.(a)
      sa0 = sig(a); sb0 = sig(b)
      t = side == 0 ? a : b
      o = side == 0 ? b : a
      begin
        mu.(t)
      rescue => e
        p [sn, mn, side, :raised, e.class, e.message[0, 40]]
      end
      so = sig(o)
      unless so == (side == 0 ? sb0 : sa0)
        p [sn, mn, side, :other_changed, so]
      end
      p [sn, mn, side, sig(t)] if side == 1 && sn == :tail || mn == :freeze
    end
  end
end

# a slice of a slice, and writes at each level
a = src
b = a[100..-1]
c = b[100..-1]
d = c[1, c.size - 2]
p sig(a), sig(b), sig(c), sig(d)
c[0] = :c0
p a[200], b[100], c[0], d[0]
a[201] = :a201
p a[201], b[101], c[1], d[0]
b << :tailb
p a.size, b.size, c.size, d.size, b[-1], c[-1]
d.map! { |x| x.to_s }
p sig(a), sig(b), sig(c), sig(d)

# frozen source and frozen slices
fa = src.freeze
fb = fa[5..-1]
p fa.frozen?, fb.frozen?
fb << 1
p fb.size, fa.size
(fa << 1) rescue p $!.class
g = src
h = g[1..-1]
h.freeze
p h.frozen?, g.frozen?
(h << 1) rescue p $!.class
g << 2
p g.size, h.size, h[-1]
k = g[0, N]
k2 = k.clone
k3 = k.dup
p k.frozen?, k2.frozen?, k3.frozen?
k2 << 1; k3 << 2
p k.size, k2.size, k3.size, g.size
kf = g[0, N].freeze.clone
p kf.frozen?
kc = g[0, N].clone(freeze: true)
p kc.frozen?

# identity, equality, hash keys, and objects kept alive only through a slice
x = Array.new(N) { |i| "s#{i}" }
y = x[N / 2..-1]
x = nil
GC.start
p y.size, y[0], y[-1], y.hash == Array.new(N - N / 2) { |i| "s#{i + N / 2}" }.hash
hk = { y => 1 }
y2 = y[0..-1]
p hk[y2], y2 == y, y2.equal?(y), y2.eql?(y)
z = y[1..-1]
y = nil
20.times { z = z[1..-1]; GC.start if z.size % 5 == 0 }
p z.size, z[0], z[-1]
z[0] = "w"
p z[0], z[1]

# the pattern the cache was made for: consume a long list from the front
items = Array.new(50_000) { |i| i }
rest = items
tot = 0
while rest.size > 0
  n = [rest.size, 37].min
  tot += rest[0] + rest[n - 1]
  rest = rest[n..-1]
end
p tot, items.size, items[-1], rest
items << :more
p items.size, items[-1]

# subclass: the slice is a plain Array, the source keeps its class
class MyAry < Array; end
m = MyAry.new(src)
ms = m[1..-1]
p ms.class, m.class, ms.size
m << 1
p m.size, ms.size

# $LOADED_FEATURES-like: a sliced global array still takes appends
$big = src
tmp = $big[0..-1]
$big << :x
p $big.size, tmp.size, $big.frozen?, tmp.frozen?
p Marshal.load(Marshal.dump(tmp)).size, tmp.inspect.size, tmp.to_a.equal?(tmp), tmp.pack("C*").size

# the receiver sliced from inside its own mutator's callback: the slice is a snapshot
# (not fill { } / sort! { }: CRuby writes through to the slice there, koruby keeps the snapshot — before ARYSHARE too)
BLK = {
  map_b:     ->(x, s) { x.map! { |v| s.(x); v + 1 } },
  sort_by_b: ->(x, s) { x.sort_by! { |v| s.(x); -v } },
  select_b:  ->(x, s) { x.select! { |v| s.(x); v.even? } },
  reject_b:  ->(x, s) { x.reject! { |v| s.(x); v.even? } },
  delete_if: ->(x, s) { x.delete_if { |v| s.(x); v % 3 == 0 } },
  keep_if:   ->(x, s) { x.keep_if { |v| s.(x); v % 3 == 0 } },
  uniq_b:    ->(x, s) { x.uniq! { |v| s.(x); v / 2 } },
  each_set:  ->(x, s) { x.each_with_index { |v, i| s.(x); x[i] = v * 2 } },
  each_shl:  ->(x, s) { x.each_with_index { |v, i| s.(x); x << v if i < 3 } },
  delete_b:  ->(x, s) { x.delete(-1) { s.(x); :none } ; x[0] = :w },
  bsearch:   ->(x, s) { x.bsearch { |v| s.(x); v >= 10 }; x[1] = :w },
  cycle:     ->(x, s) { x.each_slice(1000) { |sl| s.(x); x[0] = sl.size } },
}
BLK.each do |name, f|
  x = src
  snaps = []
  f.(x, ->(a) { snaps << a[0..-1] if snaps.size < 3 })
  p [name, sig(x), snaps.map { |t| sig(t) }]
end

# ... or from a #to_int the mutator calls on its argument
class Idx
  def initialize(x, n) = (@x = x; @n = n)
  attr_reader :snap
  def to_int = (@snap = @x[0..-1]; @n)
end
COERCE = {
  aset:      ->(x, i) { x[i] = :q },
  aset2:     ->(x, i) { x[i, 2] = [:q1, :q2, :q3] },
  delete_at: ->(x, i) { x.delete_at(i) },
  insert:    ->(x, i) { x.insert(i, :ins) },
  fill:      ->(x, i) { x.fill(:z, i, 2) },
  rotate_b:  ->(x, i) { x.rotate!(i) },
  pop_n:     ->(x, i) { x.pop(i) },
  shift_n:   ->(x, i) { x.shift(i) },
  slice_b:   ->(x, i) { x.slice!(i, 2) },
  first:     ->(x, i) { x.first(i); x[0] = :w },
  drop:      ->(x, i) { x.drop(i); x[1] = :w },
}
COERCE.each do |name, f|
  x = src
  i = Idx.new(x, 3)
  f.(x, i)
  p [name, sig(x), sig(i.snap)]
end

# a frozen-in-the-block receiver still raises
x = src
begin
  x.map! { |v| x.freeze if v == 2; v }
rescue => e
  p e.class
end
p x.frozen?, x[0, 4]
