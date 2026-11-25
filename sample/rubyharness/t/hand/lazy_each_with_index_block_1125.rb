# Lazy#each_with_index はブロック付きなら即時（test_lazy_enumerator の test_with_index、11/25）。3.times.lazy.each の戻り値は別件で外す
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { ary = []; 3.times.lazy.each_with_index { |*a| ary << a }; ary }
t { ary = []; [1,2,3].lazy.each_with_index { |*a| ary << a }; ary }
t { ary = []; [1,2,3].lazy.each_with_index { |a, i| ary << [a, i] }; ary }
t { ary = []; 3.times.lazy.with_index { |*a| ary << a }; ary }
t { ary = []; 3.times.lazy.with_index(1) { |*a| ary << a }; ary }
t { ary = []; (1..3).lazy.each_with_index { |*a| ary << a }.to_a; ary }
t { ary = []; 3.times.lazy.each_with_index.each { |*a| ary << a }; ary }
t { [1, 2, 3].to_enum.to_enum(:each_with_index).first(2) }
t { [1, 2, 3].to_enum.lazy.to_enum(:each_with_index).first(2) }
t { [1, 2, 3].to_enum.lazy.to_enum(:with_index, 1).first(2) }
t { x = [1,2].lazy; r = x.each_with_index { |a, i| }; [r.class, r.equal?(x)] }
t { x = (1..3).lazy; r = x.each_with_index { |a, i| }; [r.class, r] }
t { x = [1,2].lazy.map { |v| v * 2 }; r = x.each_with_index { |a, i| p [a, i] }; [r.class, r] }
t { [1,2,3].lazy.each_with_index.to_a }
t { [1,2,3].lazy.each_with_index.map { |a, i| a * i }.to_a }
t { [1,2,3].lazy.each_with_index.inspect }
t { [1,2,3].lazy.each_with_index { }.inspect }
t { [5,6].lazy.each_with_index { |a, i| break [a, i] } }
t { [1,2].lazy.each_with_index(1) { } }
t { [1,2,3].lazy.select(&:odd?).each_with_index { |a, i| p [a,i] } }
