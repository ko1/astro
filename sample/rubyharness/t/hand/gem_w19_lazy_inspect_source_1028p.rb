# backports test_inspect (2026-10-28, p/q): Enumerator::Lazy#inspect names the receiver of #lazy, and the
# prelude-built ops (cycle / zip / flat_map / with_index / each_slice / each_cons) name themselves
class KzLazyFoo; include Enumerable; def each; yield 1; yield 2; end; def inspect = "FOO"; end
p "foo".each_char.lazy, "foo".each_char.lazy.map(&:upcase), [3].each_with_index.lazy, { a: 1 }.lazy, { a: 1 }.each.lazy
p KzLazyFoo.new.lazy, KzLazyFoo.new.lazy.map { _1 }, ("a".."c").lazy.grep(/b/), (1..3).lazy, (1..3).lazy.take(2)
p (1..10).lazy.cycle(3), (1..10).lazy.cycle, [1].lazy.zip([2], [3]).map {}, [1].lazy.flat_map {}, [1].lazy.with_index(2)
p [1, 2].lazy.each_slice(2), [1, 2].lazy.each_cons(2), [1].lazy.cycle(2).cycle
p (1..10).lazy.map {}.flat_map {}.select {}.reject {}.grep(1).zip(?a..?c).take(10).take_while {}.drop(3).drop_while {}.cycle(3)
p "foo".each_char.lazy.map(&:upcase).first(2), (1..10).lazy.cycle(2).first(12).size, [1].lazy.zip([2]).to_a, { a: 1 }.lazy.to_a
