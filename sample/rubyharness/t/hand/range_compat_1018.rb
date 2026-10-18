# Range: Integer steps / each past a Fixnum (endless, either direction), String ranges as String#upto ("9".."10"),
# ("a"..).take, Integer..Rational bounds, === on a Range value, overlap? of incomparable types, reverse_each enums.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
max = 2**62 - 1
t(:step_max) { a = []; (max..).step { |x| a << x; break if a.size == 2 }; a }
t(:step_max2) { a = []; (max - 1..).step(2) { |x| a << x; break if a.size == 2 }; a }
t(:step_fin) { a = []; (max - 2..max + 2).step(2) { |x| a << x }; a }
t(:each_max) { a = []; (max..max + 2).each { |x| a << x }; a }
t(:neg_step) { a = []; (0..-10).step(-2) { |x| a << x }; a }
t(:neg_step_x) { a = []; (0...-10).step(-2) { |x| a << x }; a }
t(:neg_step_e) { a = []; (0..).step(-2) { |x| a << x; break if a.size == 5 }; a }
t(:neg_step_f) { a = []; (0.0..-10.0).step(-2.0) { |x| a << x }; a }
t(:neg_step_arith) { [(0..10).step(-2).to_a, (0..-10).step(-2).class] }
t(:str9) { ("9".."10").to_a }
t(:str9e) { ("9"..).take(2) }
t(:stra) { ("a"..).take(27).last }
t(:rev_endless) { (1..).reverse_each.first rescue $! }
t(:rev_beginless) { a = []; (..5).reverse_each { |x| a << x; break if a.size == 3 }; a }
t(:last_endless) { (1..).last rescue $! }
t(:first_beginless) { (..1).first rescue $! }
t(:size_r) { (1...5r).size rescue $! }
t(:frozen_init) { (1..2).send(:initialize, 1, 2) rescue $! }
t(:eqq) { (0..10) === (0..10) }
t(:bsearch_noblk) { (42...666).bsearch { |i| i >= 200 } }
t(:overlap) { (1..).overlap?("a"..) rescue $! }
t(:time_step) { t0 = Time.utc(2022, 2, 24); (t0..t0 - 1).step(-1).to_a rescue $! }
fmax = 2**62 - 1
t(:rev_endless_blk) { (1..).reverse_each {} }
t(:rev_endless_enum) { e = (1..).reverse_each; e.class }
t(:rev_endless_each) { (1..).reverse_each.each {} }
t(:rev_a_size) { ('a'..).reverse_each.size }
t(:rev_z_size) { (..'z').reverse_each.size }
t(:rev_az_size) { ('a'..'z').reverse_each.size }
t(:rev_beginless_big) { a = []; (..fmax + 1).reverse_each { |x| a << x; break if x <= fmax - 1 }; a }
t(:rev_beginless) { a = []; (..5).reverse_each { |x| a << x; break if a.size == 3 }; a }
t(:rev_beginless_x) { a = []; (...5).reverse_each { |x| a << x; break if a.size == 3 }; a }
t(:last_beginless) { (nil..10).last(3) }
t(:last_beginless_x) { (nil...10).last(3) }
t(:rev_size) { [(1...3).reverse_each.size, (1...3.3).reverse_each.size, (..3).reverse_each.size] }
