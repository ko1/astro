# ArithmeticSequence#last(n) / with_index / with_object, remainder by ±Infinity (2026-10-18)
s = 1.step(10); p s.last, s.last(1), s.last(3), 1.step(10, 3).last(2), (1..10).step(2).last(0)
p 1.step(6, 2).with_index.to_a, 1.step(6, 2).with_index(10).to_a, 10.step(5, -2).with_index.to_a, 1.step(3).with_object([]) { |x, m| m << x }
p 4.2.remainder(Float::INFINITY), 4.2.remainder(-Float::INFINITY), -4.2.remainder(Float::INFINITY), 4.remainder(-Float::INFINITY), 5.5.remainder(2), (1.0/0).remainder(Float::INFINITY).nan?
