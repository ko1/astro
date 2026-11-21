# An Array key mutated after insertion is not found by its new content, also after the index is rebuilt (CRuby keeps the hash)
s = {}; ks = (0...20).map { [_1] }; ks.each { s[_1] = 1 }; ks[3] << 9; 30.times { s[[_1, _1]] = _1 }
p s[[3, 9]], s[[3]], s.key?(ks[3]), s.size
h = {}; a = (0...100).map { [_1, :x] }; a.each_with_index { |k, i| h[k] = i }
a[7][1] = :y; a[50] << 1
200.times { |i| h[i] = i }                               # many rebuilds, Integer keys mixed in
p h[[7, :y]], h[[7, :x]], h[[50, :x, 1]], h[[50, :x]], h[[8, :x]]
h.rehash
p h[[7, :y]], h[[50, :x, 1]], h[[8, :x]]
g = {}; b = (0...40).map { [_1] }; b.each { g[_1] = true }; b[0] << 1; g.delete([5]); 40.times { g[[_1, 0]] = 1 }
p g[[0, 1]], g[[1]], g.size
p [1].hash == [1].hash, [1, [2]].eql?([1, [2]]), {[1] => 2}[[1]]
