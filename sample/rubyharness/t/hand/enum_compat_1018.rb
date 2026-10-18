# test_enum: lambdas get each_with_index's [x, i] spread (rb_yield_force_blockarg), Enumerator#to_a is a new Array with plain pairs,
# Enumerable#sum Kahan-Babuska from the first Float, inject/find_index/tally arity and types, lazy chunk, Hash/Range#uniq blocks, zip rows.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
o = Object.new; class << o; include Enumerable; def each; yield 1; yield 2; yield 3; self; end; end
cond = ->(x, i) { x % 2 == 0 }
t(:find) { o.each_with_index.find(&cond) }
t(:select) { o.each_with_index.select(&cond) }
t(:map) { o.each_with_index.map(&->(x, i) { x * i }) }
t(:ary_find) { [1, 2, 3].each_with_index.find(&cond) }
t(:ary_each) { r = []; [1, 2, 3].each_with_index.each(&->(x, i) { r << [x, i] }); r }
t(:sort_by) { o.each_with_index.sort_by(&->(x, i) { -x }) }
t(:min_by) { o.each_with_index.min_by(&->(x, i) { -x }) }
t(:group_by) { o.each_with_index.group_by(&->(x, i) { x.odd? }) }
t(:lam1) { o.each_with_index.map(&->(x) { x }) }
t(:each_slice) { o.each_slice(2).map(&->(a) { a }) }
t(:hash_lam) { {a: 1}.map(&->(k, v) { [k, v] }) }
t(:ewo) { o.each_with_object([]).map(&->(x, m) { x }) }
t(:tally_bo) { o.tally(BasicObject.new) }
t(:find_index2) { o.find_index(0, 1) }
t(:inject0) { o.inject }
t(:sum_kahan) { [100000000, *[1e-9]*10].each.sum }
t(:sum_kahan2) { [100000000, 1e-9, -100000000].each.sum }
t(:sum_kahan_r) { [100000000/1r, *[1e-9]*10].each.sum }
t(:uniq) { olympics = {1896 => 'Athens', 1900 => 'Paris', 1904 => 'Chicago', 1906 => 'Athens', 1908 => 'Rome'}; olympics.each_pair.uniq(&:last) }
t(:chunk_us) { o.chunk { |x| :_separator }.to_a }
t(:chunk_alone) { o.chunk { |x| x == 2 ? :_alone : true }.to_a }
o = Object.new; class << o; include Enumerable; def each; yield 1; yield 2; yield 3; yield 1; yield 2; self; end; end
ol = {1896 => 'Athens', 1900 => 'Paris', 1904 => 'Chicago', 1906 => 'Athens', 1908 => 'Rome'}
t(:uniq_kv) { ol.uniq { |k, v| v } }
t(:uniq_1) { ol.uniq { |kv| kv[1] } }
t(:to_a_kw) { o.to_a(foo: 1) }
t(:tally_bo) { [1].tally(BasicObject.new) }
t(:etally_bo) { o2 = Object.new; def o2.each; yield 1; end; o2.extend Enumerable; o2.tally(BasicObject.new) }
o = Object.new; def o.each; @a.each { yield _1 }; end; o.extend Enumerable
[[100000000, *[1e-9]*10], [100000000, 1e-9, -100000000], [100000000/1r, *[1e-9]*10], [1e-9, 100000000/1r, *[1e-9]*10],
 [1.0, Float::INFINITY, -Float::INFINITY], [1, Float::NAN, 2.0], [1.0, 2, 3r], [0.1, 0.2, 0.3], [1, 2], [1, 2.5, "x"], [3.0, 1e100, 1.0, -1e100],
 [Float::INFINITY, 1.0], [2**70, 0.5, 1]].each do |a|
  o.instance_variable_set(:@a, a); p((o.sum rescue $!), (o.sum(0.0) rescue $!))
end
o.instance_variable_set(:@a, ["a", "b"]); p o.sum("")
o = Object.new; def o.each; yield 1; yield 2; end; o.extend Enumerable
[o, [1, 2], (1..2), (1.0..2.0).step(1), {a: 1}].each do |r|
  p((r.inject rescue $!), (r.inject(5) rescue $!), (r.inject(1, 2, 3) rescue $!), (r.inject(:+) rescue $!), (r.inject("+") rescue $!), (r.inject(1, :+) rescue $!))
end
p((1..3).inject { _1 * _2 }, (1..0).inject(:+), ('a'..'c').inject(:+))
o = Object.new; def o.each; yield 1; yield 2; yield 3; yield 1; yield 2; end; o.extend Enumerable
e = o.chunk { |x| :_foo }; puts "made"; (e.to_a rescue p $!)
p o.chunk { |x| x.odd? }.to_a, o.chunk { |x| x == 3 ? :_separator : true }.to_a, o.chunk.with_index { |elt, i| elt - i }.to_a
p o.chunk { |x| x == 2 ? :_alone : true }.to_a, o.chunk { |x| x.odd? }.size
n = 0; e = o.chunk { |x| n += 1; true }; e.to_a; e.to_a; p n
[1].zip([2], &->(a, b) { p [a, b] }) rescue p $!
[1].zip([2], &->(a) { p a }) rescue p $!
[1].zip([2], &->(*a) { p a }) rescue p $!
[1].zip([2], &->(a, *b) { p [a, b] }) rescue p $!
[1].zip([2], &->(a, b = 9) { p [a, b] }) rescue p $!
[1].zip([2, 3], &->(a, b) { p [a, b] }) rescue p $!
[1].zip([2], [3], &->(a, b) { p [a, b] }) rescue p $!
e = [5, 6].each_with_index; a = e.to_a; a << 7; p e.to_a, e.count, a.equal?(e.to_a)
p [5, 6].each_with_index.to_a.each.map { |x| x }
p((1..100).uniq { |x| (x**2) % 10 }.first(6))
obj = eval("class C\u{1f5ff}; self; end").new; ((1..1).zip(obj) rescue p $!)
k = Class.new { include Enumerable; def each; yield 1; yield 2; end }
Integer.class_eval { alias_method :__orig_plus, :+; private :+ }
begin
  p((k.new.inject(:+) rescue $!.class), ([1, 2].inject(:+) rescue $!.class), ((1..2).inject(:+) rescue $!.class), ({a: 1}.inject(0, :+) rescue $!.class))
ensure
  Integer.class_eval { public :+ }
end
p 1.send(:+, 2), (1.send(:+, []) rescue $!)
