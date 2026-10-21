# Enumerator::Lazy#with_index hands the value and its index on as two values (CRuby's packed memo): a
# 2-param lambda downstream takes them apart, a 1-param block sees the value.
p (0..Float::INFINITY).lazy.with_index(2).map(&->(i, j) { [i - 1, j] }).take(2).to_a
p (0..Float::INFINITY).lazy.with_index(2).map { |i, j| [i - 1, j] }.take(2).to_a
p (0..3).lazy.with_index.map { |x| x }.to_a
p (0..3).lazy.with_index.to_a
p (0..3).lazy.with_index.select { |x, i| i.odd? }.to_a
p %w[a b].lazy.with_index.filter_map { |x, i| x * i }.to_a
p (0..3).lazy.with_index.first(2)
a = []
p (0..Float::INFINITY).lazy.with_index(2) { |i, j| a << [i - 1, j] }.take(2).to_a, a
p (0..2).lazy.with_index.select { |x| p [:s, x]; true }.first(2)
p (0..2).lazy.with_index.map { |x| x }.first(2)
p (0..2).lazy.with_index.reject { |*x| p [:r, x]; false }.first(1)
p (0..2).lazy.with_index.filter_map(&->(a, b) { a + b }).first(3)
p((begin; (0..2).lazy.with_index.select(&->(a, b) { b > 0 }).first(3); rescue => e; e.class; end))
p (0..2).lazy.with_index.take_while { |x| p [:tw, x]; true }.first(1)
p (0..2).lazy.with_index.uniq { |x| p [:u, x]; x }.first(1)
