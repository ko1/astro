# Lazy#tap_each, take(-1), eager size, zip with a block; Array#zip / Range#zip with non-Integer ranges and other iterables (2026-10-18)
def t = (yield rescue $!)
p t { (1..3).lazy.take(-1) }, [1,2,3].lazy.map{}.eager.size, [1,2,3].lazy.size
ary = []; r = (1..3).lazy.zip("a".."c") { |x, y| ary << [x, y] }; p r, ary
p (0..Float::INFINITY).lazy.with_index.take(2).to_a
out = []; e = (1..Float::INFINITY).lazy.tap_each { |x| out << x }.select(&:even?).first(5); p out, e
p t { [].lazy.tap_each }, [1, 2, 3].lazy.tap_each { }.map { _1 * 2 }.first
p [1,2,3].zip("a".."c"), [1,2].zip(3..4), [1,2].zip(0..), [1,2,3].zip(:a..:b), (1..3).zip("a".."c"), (1..3).zip([4]), (1..2).zip({a: 1}), (1..2).zip(Struct.new(:x).new(1))
p t { (1..2).zip(1.0..2.0) }
