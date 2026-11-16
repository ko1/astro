# a large slice shares its source's elements until either side is written (EXPERIMENT ARYSHARE), part 2:
# payloads small enough to live in the moving heap, frozen-state readers, and singleton / define paths
def src(n) = Array.new(n) { |i| "e#{i}" }
def sig(a) = [a.size, a[0], a[-1], a.frozen?, a.join.size]

# around the share threshold, in the moving heap (not the large-object space)
[63, 64, 65, 127, 128, 200, 511].each do |n|
  a = src(n)
  bs = [a[1..], a[0, n], a.drop(n / 2), a[n / 3..]]
  GC.start
  junk = Array.new(2000) { |i| [i, "j#{i}"] }
  GC.start
  bs.each_with_index { |b, i| b[0] = "w#{i}" }
  a << "tail"
  GC.start
  p [n, sig(a), bs.map { |b| sig(b) }, junk.size]
end

# many views of one medium payload, GC between every step, then each side written
a = src(300)
vs = (0..8).map { |k| a[k * 10..] }
5.times { GC.start; Array.new(500) { |i| "g#{i}" } }
p vs.map { |v| [v.size, v[0], v[-1]] }
vs.each_with_index { |v, k| v[1] = k; GC.start }
p vs.map { |v| [v[0], v[1], v[2]] }, a[0, 3], a.size
a.clear
GC.start
p vs.map(&:size), vs.last[-1]

# a view kept, the source dropped (and the other way round)
v = src(400)[100..]
GC.start; GC.start
p v.size, v[0], v[-1]
s = src(400)
w = s[1..]
w = nil
GC.start
s << :x
p s.size, s[-1], s[0]

# view of a view of a view, medium sized, written at each level after GCs
a = src(256)
b = a[10..]; c = b[10..]; d = c[10..]
GC.start
d << :d; GC.start; c[0] = :c; GC.start; b.pop; GC.start; a.shift
p sig(a), sig(b), sig(c), sig(d)

# frozen-state readers
a = src(100)
b = a[1..]
p a.frozen?, b.frozen?, Ractor.shareable?(a), Ractor.shareable?(b)
c = a.clone
d = b.clone(freeze: false)
e = b.clone(freeze: true)
p c.frozen?, d.frozen?, e.frozen?
c << 1; d << 2
p c.size, d.size, a.size, b.size
(e << 3) rescue p $!.class
f = a.dup; g = b.dup
f << 4; g << 5
p f.size, g.size, a.size, b.size
m = Marshal.load(Marshal.dump(b))
p m.frozen?, m.size, m == b, b.hash == m.hash, b.eql?(m), b.inspect.size
sh = Ractor.make_shareable(a[2..])
p sh.frozen?, a.frozen?, sh.size
a << :after_share
p a.size, a.frozen?, sh.size

# freeze on each side, then the other side written
a = src(120); b = a[1..]
a.freeze
p a.frozen?, b.frozen?
b << 1
p b.size, a.size
(a << 1) rescue p $!.class
a = src(120); b = a[1..]
b.freeze
a[0] = :a0
p a[0], b[0], b.frozen?, a.frozen?
(b[0] = 1) rescue p $!.class

# singleton classes and methods on a sharing Array
a = src(100)
a.singleton_class
b = a[1..]
def a.hi = :hi_a
p a.hi, a.frozen?, b.frozen?
a.define_singleton_method(:hey) { :hey }
p a.hey
b.extend(Comparable)
p b.is_a?(Comparable), a.is_a?(Comparable)
class << b
  def ho = :ho_b
end
p b.ho, a[0], b[0]
$g = src(100)
class << $g
  $h = $g[1..]
  def inner = :inner
end
p $g.inner, $h.size, $g.frozen?, $h.frozen?
x = src(100)
x.instance_variable_set(:@iv, 1)
y = x[1..]
x.instance_variable_set(:@iv, 2)
y.instance_variable_set(:@jv, 3)
p x.instance_variable_get(:@iv), y.instance_variable_get(:@jv), x.size, y.size

# self-referential writes
a = src(80); b = a[0..]
a.concat(a)
p a.size, b.size, a[80], b[-1]
a = src(80); b = a[1..]
a.replace(b)
p a.size, a[0], b.size
a = src(80); b = a[1..]
b.concat(b)
p b.size, a.size, b[79]
a = src(80); b = a[1..]
a[0..] = b
p a.size, a[0], b[0]
a = src(80); b = a[1..]
a.push(*b)
p a.size, a[-1], b.size
a = src(80); b = a[1..]
b.unshift(*a)
p b.size, b[0], a.size

# each / map over self while slicing and writing ahead
a = src(100)
seen = []
a.each_with_index do |v, i|
  t = a[0..] if i == 0
  a[i + 1] = "ahead" if i < 3
  seen << v if i < 5
end
p seen, a[0, 5]
a = src(100)
r = a.map.with_index { |v, i| (a[1..] if i == 0); a[i + 1] = :z if i == 0; v }
p r[0, 3], a[0, 3]
a = src(100)
a.map!.with_index { |v, i| (b = a[2..]) if i == 0; "#{v}#{i}" }
p a[0, 3], b[0, 2]
a = src(100)
a.select!.with_index { |v, i| (b = a[2..]) if i == 0; i.even? }
p a.size, a[0, 3], b.size, b[0]
a = src(100)
a.sort_by! { |v| (b ||= a[1..]); [-v.size, v] }
p a[0], b[0]

# Comparable / sort / hash on shared elements
a = Array.new(100) { |i| 100 - i }
b = a[1..]
p b.sort[0, 3], b.max, b.sum, b.hash == a[1..].hash, b == a.drop(1), a.sort!.first, b.first

# the singleton class made before the share, then written through
a = Array.new(100) { |i| i }
sc = a.singleton_class
b = a[1..]
r = []
r << ((sc.class_eval { def zz = 1 }; a.zz) rescue $!.class)
r << ((sc.define_method(:q) { 2 }; a.q) rescue $!.class)
r << ((sc.attr_accessor :foo; a.foo = 3; a.foo) rescue $!.class)
r << ((sc.alias_method :zz2, :zz; a.zz2) rescue $!.class)
r << ((sc.const_set(:K, 1); sc::K) rescue $!.class)
r << ((sc.send(:include, Comparable); a.is_a?(Comparable)) rescue $!.class)
b2 = a[1..]
r << ((sc.class_variable_set(:@@cv, 1)) rescue $!.class)
r << ((sc.remove_method(:zz); a.respond_to?(:zz)) rescue $!.class)
r << a.frozen? << b.frozen? << sc.frozen?
p r
