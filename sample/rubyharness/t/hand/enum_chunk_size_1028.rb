# Enumerable#chunk / Lazy#chunk without a block: the enumerator's size is the receiver's #size (nil without one)
p (0..3).chunk.size, [1, 2].chunk.size, {a: 1}.chunk.size, Struct.new(:a).new(1).chunk.size
p (1..3).lazy.chunk.size, [1, 2].each.chunk.size
o = Object.new
def o.each; yield 1; yield 2; end
o.extend(Enumerable)
p o.chunk.size
def o.size; 7; end
p o.chunk.size
p (0..3).chunk.each { _1.odd? }.to_a
p (1..4).lazy.chunk.each { _1 > 2 }.to_a
