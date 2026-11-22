# Lazy#to_enum(meth) feeds values with yielder.yield, so a method that uses its block's value (map / take_while / select ...) gets it back (CRuby)
def t = (yield rescue [$!.class, $!.message])
e = (1..6).lazy
p t { e.to_enum(:map).each { _1 * 2 }.first(3) }, t { e.to_enum(:select).each(&:even?).first(2) }
p t { e.to_enum(:take_while).each { _1 < 4 }.to_a }, t { [3, 1, 2].lazy.to_enum(:sort_by).each { -_1 } }
p t { (1..3).lazy.to_enum(:each_slice, 2).to_a }, t { (1..3).lazy.to_enum(:with_index, 1).to_a }, t { (1..3).lazy.to_enum(:each_with_index).map { |a, i| a * i }.to_a }
p t { %w[a b].lazy.to_enum(:map).with_index.to_a }, t { e.to_enum(:drop_while).each { _1 < 5 }.to_a }, t { e.to_enum(:reject).each(&:odd?) }
p t { (1..Float::INFINITY).lazy.to_enum(:map).first(2) }, t { (1..Float::INFINITY).lazy.to_enum(:take_while).first(2) }
