# Enumerator: with_index from an offset past a Fixnum, Enumerator::Generator#each, peek / peek_values copies,
# frozen enumerators refuse external iteration.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
t(:wi_big) { [1, 2, 3].each.with_index(2**62).to_a }
t(:wi_big_blk) { a = []; [1, 2, 3].each.with_index(2**62) { |x, i| a << [x, i] }; a }
t(:wi_max) { [1, 2].each.with_index(2**62 - 1).to_a }
t(:wi_neg) { [1, 2].each.with_index(-2**62).to_a }
t(:gen) { g = Enumerator::Generator.new { |y| y << 1 << 2 << 3; :foo }; g2 = g.dup; a = []; r = g.each { |x| a << x }; b = []; r2 = g2.each { |x| b << x }; [r, a, r2, b] }
t(:gen_proc) { g = Enumerator::Generator.new(proc { |y| y << 4 << 5; :foo }); a = []; [g.each { |x| a << x }, a] }
t(:gen_noblk) { Enumerator::Generator.new }
t(:gen_bad) { Enumerator::Generator.new(1) }
t(:gen_frozen) { g = Enumerator::Generator.new { }; g.freeze; begin; g.__send__(:initialize, proc { |y| y << 4 }); rescue FrozenError => e; e.class; end }
t(:gen_args) { g = Enumerator::Generator.new { |y, x| y << 1 << 2 << 3; x }; a = []; [g.each(:bar) { |x| a << x }, a] }
t(:peek) { o = Object.new; def o.each; yield 1, 2; end; e = o.to_enum; a = e.peek; a << 3; e.peek }
t(:peekv) { o = Object.new; def o.each; yield 1, 2; end; e = o.to_enum; a = e.peek_values; a << 3; e.peek }
t(:frz) { e = 3.times.freeze; begin; e.next; rescue FrozenError => x; [x.class, x.message]; end }
t(:frz2) { e = 3.times.freeze; e.peek_values }
