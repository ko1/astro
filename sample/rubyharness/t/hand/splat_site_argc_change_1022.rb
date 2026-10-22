# A splat call site's argc changes between calls: the cache's entry (a method with optionals has one per count,
# taken for the first call) must not be used for another count (the arguments came out shifted: radius).
class C
  def rb(name, attributes = {}, &block) = [name, attributes]
  def rn(name, attributes = {}) = [name, attributes]
  def ry(name, attributes = {}) = [name, attributes, block_given?]
end
c = C.new
def v1(c, *ps) = c.rb(*ps)
p v1(c, 'h'), v1(c, 'a', 'b')
def v2(*ps) = C.new.rb(*ps)
p v2('h'), v2('a', 'b')
def v3(*ps) = C.new.rn(*ps)
p v3('h'), v3('a', 'b')
def v4(*ps) = C.new.ry(*ps)
p v4('h'), v4('a', 'b')
def v5(c, a) = c.rb(*a)
p v5(c, ['h']), v5(c, ['a', 'b'])
def v6(c, a, b = nil) = b ? c.rb(a, b) : c.rb(a)
p v6(c, 'h'), v6(c, 'a', 'b')
class C2
  def rb(name, attributes = {}, &block) = [name, attributes, block&.call]
  def rq(a, b = 1, c = 2) = [a, b, c]
  def rs(a, b) = [a, b]
end
c = C2.new
def w1(c, *ps, &blk) = c.rb(*ps, &blk)
p w1(c, 'h') { 1 }, w1(c, 'a', 'b') { 2 }, w1(c, 'x')
def w2(c, *ps) = c.rb(*ps) { 3 }
p w2(c, 'h'), w2(c, 'a', 'b'), w2(c, 'z')
def w3(c, *ps) = c.rq(*ps)
p w3(c, 1), w3(c, 1, 2), w3(c, 1, 2, 3), w3(c, 1)
def w4(c, *ps) = c.rs(*ps)
p w4(c, 1, 2)
p((w4(c, 1) rescue $!.message))
