# Integer#times without a block is a lazy Enumerator (no 0...n array up front); its size is max(self, 0)
e = 5.times
p e, e.size, e.to_a, e.next, e.with_index.to_a.last
p (-3).times.size, (-3).times.to_a, 0.times.to_a
p((2**64).times.class, (2**64).times.size, (2**64).times.first(3), (2**40).times.take(2))
p (-(2**64)).times.size, (-(2**64)).times { raise }
p 3.times.map { _1 * 2 }, 4.times.select(&:even?), 3.times.each_slice(2).to_a
p 3.times { }, (2**64).times { break :brk }
