# Enumerator::Yielder.new { } by hand, Chain#with_index / #with_object (no C struct), Lazy + Lazy stays lazy (2026-10-18)
e = Enumerator.new { |y| y << 1 }; e.to_a
def t = (yield rescue $!)
a = []; y = Enumerator::Yielder.new { |x| a << x }; p((y << 1 << 2 << 3).equal?(y), a)
a = []; y = Enumerator::Yielder.new { |x| a << x }; p y.yield(1), y.yield(2), y.yield(4, 5)
a = []; y = Enumerator::Yielder.new { |*x| a.concat(x) }; p y.yield(1), y.yield(2, 3)
p t { Enumerator::Yielder.new }
a = []; y = Enumerator::Yielder.new { |x| a << x }; b = y.to_proc; p b.call(1), a; e = Enumerator.new { |yy| [1, 2, 3].each(&yy) }; p e.to_a
p [3].chain([4]).with_index.to_a, [3].chain([4]).with_index(1).to_a, [3].chain([4]).with_object([]).to_a
a = (10..).lazy.select(&:even?).take(10); b = (20..).lazy.select(&:odd?); c = (a + b).select { _1 % 3 == 0 }; p c.class, c.next, c.next, c.next, c.next, c.next, c.next, c.first(3); p ([1].each + [2]).class, ([1].each + [2]).to_a
