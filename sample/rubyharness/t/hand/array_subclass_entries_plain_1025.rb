# Array#entries is a new plain Array, also for an Array subclass (will_paginate's Collection#entries)
class C < Array; end
c = C.new([1, 2])
p c.entries.class, c.to_a.class, c.to_ary.class, c.entries.equal?(c), [1].entries.equal?([1])
a = [3]; p a.entries.equal?(a), a.to_a.equal?(a)
