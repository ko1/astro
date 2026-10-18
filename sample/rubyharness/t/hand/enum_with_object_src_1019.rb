# with_object / with_index(n).each drive the source method with the block, so its value reaches
# delete_if / select! / a user method; Enumerable#cycle(n) converts n before the size
a = [2, 5, 2, 1, 5, 3, 4, 2, 1, 0]
obj = {}
ret = a.delete_if.with_object(obj) { |i, seen| if seen.key?(i) then true else seen[i] = true; false end }
p ret.equal?(obj), a
d = [1, 2, 3, 4]; p d.select!.with_object([]) { |x, o| o << x; x.even? }, d
h = { a: 1, b: 2 }; p h.reject!.with_object(:m) { |(k, v), m| v.odd? }, h
o = Object.new; def o.foo; p [yield(1), yield(2)]; :ret; end
p o.to_enum(:foo).with_object(:m) { |x, m| x * 10 }
p o.to_enum(:foo).each_with_object(:m) { |x, m| x * 10 }
p o.to_enum(:foo).with_index(1).each { |x, i| x * 10 + i }
p o.to_enum(:foo).with_index(1).to_a, o.to_enum(:foo).with_object(:m).to_a
p [1, 2, 3].map.with_object(:m) { |x, m| x * 10 }, [1, 2, 3].each.with_index(1).map { |x, i| x * i }
p ([].to_enum { 0 }.cycle("").size rescue $!), [1, 2].to_enum.cycle(2).size, [1].each.cycle(2.5).size, [1, 2].each.cycle.size
p [1, 2].each.cycle(2).to_a, [1, 2].each.cycle(-1).to_a, ([1].each.cycle("x") { } rescue $!)
