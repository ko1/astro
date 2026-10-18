# Integer iterations across the Fixnum edge (2**62): Range first(n) / ArithmeticSequence first / each go on as
# Bignums instead of wrapping negative, alongside the forms that already did (upto, step, Range#each).
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
M = 2**62 - 1
t(:upto) { a = []; (M - 1).upto(M + 1) { a << _1 }; a }
t(:downto) { a = []; (-M).downto(-M - 2) { a << _1 }; a }
t(:step) { a = []; (M - 1).step(M + 2, 2) { a << _1 }; a }
t(:step_neg) { a = []; (-M).step(-M - 3, -2) { a << _1 }; a }
t(:times_big) { a = 0; 3.times { a += M }; a }
t(:range_each) { a = []; (M - 1..M + 1).each { a << _1 }; a }
t(:range_step) { a = []; (M - 1..M + 3).step(2) { a << _1 }; a }
t(:range_map) { (M - 1..M + 1).map { _1 } }
t(:range_to_a) { (M - 1..M + 1).to_a }
t(:range_sum) { (M - 1..M + 1).sum }
t(:range_size) { (M - 1..M + 1).size }
t(:range_count) { (M - 1..M + 1).count }
t(:range_last) { (M - 1..M + 1).last(2) }
t(:range_min_max) { [(M - 1..M + 1).min, (M - 1..M + 1).max, (-M - 2..-M).minmax] }
t(:range_include) { (M - 1..M + 1).include?(M + 1) }
t(:range_first) { (M - 1..).first(3) }
t(:aseq) { ((M - 1)..).step(2).first(3) }
t(:aseq2) { (M - 1).step(by: 2).first(3) }
t(:aseq_last) { ((M - 1)..(M + 3)).step(2).last(2) }
t(:each_slice) { (M - 1..M + 1).each_slice(2).to_a }
t(:int_pred) { [(-M - 1).pred, M.succ, (-M - 1) - 1, M + 1] }
t(:sum_blk) { [M, 1].sum { _1 } }
t(:inject) { [M, M].inject(:+) }
t(:rev) { a = []; (M - 1..M + 1).reverse_each { a << _1 }; a }
t(:digits) { (M + 1).digits.size }
t(:cycle_wi) { a = []; [1, 2].each_with_index.with_index(M) { |(x, i), j| a << j }; a }
t(:aseq_each) { a = []; ((M - 1)..).step(2).each { |x| a << x; break if a.size == 3 }; a }
t(:aseq_each_neg) { a = []; ((-M + 1)..).step(-2).each { |x| a << x; break if a.size == 3 }; a }
t(:aseq_each_b) { a = []; ((M - 3)..(M + 3)).step(2).each { |x| a << x }; a }
