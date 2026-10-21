# Hash#shift in O(1): the pairs shifted off the front stay out of every lookup, copy and growth.

def check(h, ref)
  ok = h.size == ref.size && h.to_a == ref && ref.all? { |k, v| h.key?(k) && h[k] == v } &&
       !h.key?(:gone) && h.keys == ref.map(&:first)
  raise "mismatch #{h.size} #{ref.size}" unless ok
end

[0, 5, 40, 300].each do |n|
  h = {}; ref = []
  n.times { |i| h[i] = i * 2; ref << [i, i * 2] }
  rng = Random.new(n + 1)
  2000.times do |step|
    case rng.rand(6)
    when 0, 1 then (k, v = h.shift; e = ref.shift; raise "shift #{k.inspect}" unless [k, v] == (e || [nil, nil]))
    when 2 then k = rng.rand(10_000); (ref.reject! { |a, _| a == k }; ref << [k, step]) ; h.delete(k); h[k] = step
    when 3 then k = ref.empty? ? 1 : ref[rng.rand(ref.size)][0]; h.delete(k); ref.reject! { |a, _| a == k }
    when 4 then k = rng.rand(10_000); h[k] = -step; (i = ref.index { |a, _| a == k }) ? ref[i][1] = -step : ref << [k, -step]
    when 5 then d = h.dup; check(d, ref); d[:x] = 1; check(h, ref)
    end
    check(h, ref) if step % 97 == 0
  end
  check(h, ref)
  p [n, h.size, h.first, h.sum { |k, v| k + v }]
end

# string keys, then the LRU idiom: shift the oldest, push the newest
h = {}
50.times { |i| h["k#{i}"] = i }
10_000.times { |i| h.shift; h["n#{i}"] = i }
p h.size, h.first, h["n9999"], h["k3"], h.key?("n9950"), h.key?("n9949")

# compare_by_identity
a = (0...40).map { |i| "s#{i}" }
h = {}.compare_by_identity
a.each_with_index { |s, i| h[s] = i }
20.times { h.shift }
p h.size, h[a[20]], h[a[19]], h["s20"], h.first
GC.start
p h[a[25]], h.select { |k, _| k == "s30" }.size

# nil / false keys after a shift (the shifted-off slots must not look like a nil key)
h = {}
20.times { |i| h[i] = i }
h[nil] = :n; h[false] = :f
5.times { h.shift }
p h[nil], h[false], h.key?(nil), h.size, h.first
h.shift until h.empty?
p h, h[nil], h.size
h[1] = 2
p h, h.first

# shift until empty and refill past the index threshold
h = {}
3.times do |r|
  100.times { |i| h[[r, i]] = i }
  p h.size, h[[r, 50]]
  100.times { h.shift }
  p h.size, h.empty?
end

# iteration while shifting
h = (1..30).to_h { |i| [i, i] }
seen = []
h.each { |k, _| seen << k; h.shift if k.odd? }
p seen.size, h.size, h.first
