# Array#== with a non-Array asks rb_respond_to(:to_ary), which a #respond_to_missing? override answers too (a
# delegating proxy: bindata's Uint8Array); String / Hash already did.
class W
  def initialize(a) = @a = a
  def ==(o) = o == @a
  def respond_to_missing?(s, p = false) = @a.respond_to?(s, p)
  def method_missing(s, ...) = @a.send(s, ...)
end
w = W.new([1, 2, 3])
p [1, 2, 3] == w, w.respond_to?(:to_ary)
class W2
  def initialize(a) = @a = a
  def ==(o) = o == @a
  def to_ary = @a
end
p [1, 2, 3] == W2.new([1, 2, 3])
p "ab" == Struct.new(:s) { def to_str = s; def ==(o) = o == s }.new("ab")
class P2
  def initialize(a) = @a = a
  def ==(o) = o == @a
  def respond_to_missing?(s, p = false) = @a.respond_to?(s, p)
  def method_missing(s, ...) = @a.send(s, ...)
end
p "ab" == P2.new("ab"), {a: 1} == P2.new({a: 1}), [1] == P2.new([1])
p "ab".eql?(P2.new("ab")), (1 == P2.new(1))
p [1, 2] <=> P2.new([1, 2])
p "ab" <=> P2.new("ab")
