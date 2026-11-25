# 値を持つ Enumerator（3.times など）の lazy の each { } は元の each の戻り値を返す（11/25、todo「3.times.lazy.each」）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { 3.times.lazy.each { } }
t { 3.times.lazy.each { |x| break x if x == 1 } }
t { [1, 2].each.lazy.each { } }
t { [1, 2].each_slice(1).lazy.each { } }
t { "ab".each_char.lazy.each { } }
t { 5.upto(7).lazy.each { } }
t { 3.downto(1).lazy.each { } }
t { 1.step(5, 2).lazy.each { } }
t { {a: 1}.each.lazy.each { } }
t { (1..3).each.lazy.each { } }
t { 3.times.lazy.map { |x| x * 2 }.each { } }
t { 3.times.lazy.select(&:odd?).each { } }
t { 3.times.lazy.each { |x| x }.class }
t { l = 3.times.lazy; a = []; l.each { |x| a << x }; a }
t { l = 3.times.lazy; [l.map { |x| x + 1 }.to_a, l.first(2), l.to_a, l.size, l.inspect] }
t { 3.times.lazy.each }
t { 3.times.lazy.each.equal?(nil) }
t { l = 3.times.lazy; l.dup.each { } }
t { l = 3.times.lazy; l.eager.each { } }
t { 3.times.lazy.with_index.each { } }
t { 3.times.lazy.each_with_index { } }
t { 3.times.lazy.take(2).each { } }
t { [5.upto(7).each { }, 3.downto(1).each { }, 5.upto(7).with_index { }, 5.upto(7).each_with_index { }, 5.upto(7).map { |x| x }] }
t { [7.upto(5).each { }, 3.downto(5).each { }, 5.upto(5).each { }, 5.upto(7).size] }
t { 5.upto(7).each { |x| break x if x == 6 } }
t { 5.upto(7).with_index(1).to_a }
