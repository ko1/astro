# unpack("u") follows pack.c (the result is sized 3/4 of the input)
p "\"\n".unpack("u"), "! \r \n".unpack("u"), "#86)C\n#9&5F\n".unpack("u"), "#86)CX\n#9&5FX\n".unpack("u")
p ["abcdefghij"].pack("u").unpack("u"), "".unpack("u"), "!80``\nxyz".unpack("uA*")
p(("foo".unpack("C".encode("UTF-32BE")) rescue $!.class), ("foo".unpack1("C".encode("UTF-16LE")) rescue $!.class))
p(([0].pack("c", {}) rescue $!), ([0].pack("c", foo: 1) rescue $!))
fmt = "CC"; o = Object.new; o.define_singleton_method(:to_int) { fmt.clear; 0 }
p(([o, o].pack(fmt) rescue $!))

# lazy sizes and with_index
p Enumerator::Lazy.new([1, 2, 3], 3) { |y, v| y << v }.with_index.size
ob = Object.new; def ob.each; yield 1; yield 2; end; def ob.size; 2; end; ob.extend(Enumerable)
p ob.lazy.size, ob.lazy.cycle.size, ob.lazy.cycle(3).size, (ob.lazy.cycle("").size rescue $!.class)
p (0..Float::INFINITY).lazy.with_index(2, &->(i, j) { [i, j] }).take(2).to_a
p (0..Float::INFINITY).lazy.with_index.take(2).to_a, (1..3).lazy.each_with_index.map { |v, i| v * i }.to_a
r = []; p (1..3).lazy.with_index { |v, i| r << [v, i] }.to_a, r

# join re-reads the array after #to_str
x = Struct.new(:ary).new
def x.to_str; ary[2] = [0, 1, 2]; "z"; end
x.ary = ["a", "b", "c", x]
p x.ary.join("")
y = Struct.new(:ary).new
def y.to_str; ary.clear; ary[0] = "b"; "z"; end
y.ary = Array.new(10) { "a" } << y
p y.ary.join("")
cnt = 0; z = Object.new; z.define_singleton_method(:to_str) { cnt += 1; "Z" }
p ["a", z, 1].join("-"), cnt
p (0..Float::INFINITY).lazy.with_index(2).map { |i, j| [i - 1, j] }.take(2).to_a
e = Enumerator.new { |y| y.yield 1, 2 }; a = nil; e.lazy.with_index.each { |*x| a = x }; p a

# defined? on a parenthesised group of statements
p defined? (;x), defined? (x;), defined?(()), defined?((a, b = 1, 2)), defined?((x)), defined?((1; 2)), defined?((String))
