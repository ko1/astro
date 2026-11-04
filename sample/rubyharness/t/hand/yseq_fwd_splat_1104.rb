# C iterators through korb_yseq (2026-11-04): a forwarded Proc (each(&pr)), one Array spread over |a, b|, a lambda
# (arity kept), break / next / redo-free returns, and the iterators moved onto it (map!, reverse_each, each_slice,
# flat_map, uniq, transform_values, Hash#each_with_object, upto / downto, step, Range#map).  vs ruby.
pr = proc { |x| x * 2 }
p [1, 2, 3].map(&pr), [1, 2, 3].each(&pr), (1..3).map(&pr)
acc = []
sum = proc { |x| acc << x }
[4, 5].each(&sum); 1.upto(3, &sum); 3.downto(1, &sum); 1.step(7, 3, &sum); [6, 7].reverse_each(&sum)
p acc
pairs = [[1, :a], [2, :b], [3]]
p pairs.map { |n, s| [s, n] }, pairs.each_slice(2).map { |a, b| [b, a] }
two = proc { |a, b| [b, a] }
p pairs.map(&two), pairs.flat_map(&two)
p((1..4).map { |a, b| [a, b] })
lam = ->(a, b) { a + b }
p [[1, 2], [3, 4]].map(&lam) rescue p $!.class
lam1 = ->(x) { x + 1 }
p [1, 2].map(&lam1)
p [1, 2, 3].each { |x| break x * 10 if x == 2 }
p [1, 2, 3].map { |x| next 0 if x == 2; x }
br = proc { |x| next -x }
p [1, 2].map(&br)
def first_big(a) = a.each { |x| return x if x > 1 }
p first_big([1, 5, 9])
m = [1, 2, 3]; m.map! { |x| x * x }; p m
m2 = [1, 2, 3]; m2.map!(&pr); p m2
p [1, 2, 3, 4].uniq { |x| x % 2 }, [3, 1, 2].uniq(&pr)
h = { a: 1, b: 2 }
p h.transform_values { |v| v * 3 }, h.transform_values(&pr)
p h.each_with_object([]) { |(k, v), o| o << [v, k] }
p h.each_with_object([]) { |kv, o| o << kv }
eo = proc { |(k, v), o| o << k }
p h.each_with_object([], &eo)
o = Object.new; def o.to_ary = [:x, :y]
p [o].map { |a, b| [a, b] }
self_check = Object.new
def self_check.run = [1].map { |_| self.equal?(self_check_ref) }
def self_check.self_check_ref = self
p self_check.run
class Box; def initialize = @v = 7; def mk = proc { |x| x + @v }; end
p [1, 2].map(&Box.new.mk)
GC.start
p [10, 20].each_slice(1).map(&pr), (1..3).step(1).map { |x| x }
