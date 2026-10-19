# Integer#step with non-Numeric operands asks the operands; ArithmeticSequence inspect/size; Math honors a reopened to_f;
# basename(".*") skips leading dots; File.join's result encoding; Symbol#inspect under default_internal
def t; yield; rescue => e; [e.class, e.message]; end
e = 1.step(10, {by: "1"})
p t { e.next }, t { e.size }
e = 1.step(to: "10")
p t { e.next }, t { e.size }
p t { 1.step(10, "1") { break } }, t { 1.step(10, "1").size }, t { 1.0.step(2, "1") { } }, t { 1.0.step(2, "1").size }
p t { 1.step(nil, "1").size }, t { 1.step(3, Object.new) { } }, t { 1.step(3, Object.new).size }, t { 1.step(Object.new, 1) { } }
p t { 1.step(10, foo: nil, bar: 1) {} }, t { 1.step(10, foo: nil).size }, t { 1.step(3, **{}).to_a }, t { 1.step(10, to: 11) {} }
h = {by: 2}; p 1.step(5, **h).to_a, 1.step(10, 3).to_a, 10.step(1, -3).to_a, 1.step(3, 1r).to_a
p 1.step(by: 2, to: 5), 1.step(5, 2), 1.step(5, by: 2), 1.step(to: 5), 1.step(by: 2), 1.step(by: 2, to: nil), 1.step, 1.step(10), ((1..10) % 3)
b = 2**62
p (-b).step(b, 1).size, (-b).step(b - 1, 1).size, (1..(2**64)).step(1).size, 1.step(2**65, 2**63).size, (2**64).step(1, -1).size
p 1.step(10**400, 10**399).size, 1.step(10**400, 3).size.to_s.size, (0.0).step(4611686018427387904.0, 1.0).size

class Integer
  alias _to_f_1019 to_f
  def to_f = (self + 1)._to_f_1019
end
p Math.cos(0), Math.log(0), Math.log2(1 << 64), Math.sqrt(3)
class Integer
  undef to_f; alias to_f _to_f_1019; undef _to_f_1019
end
p Math.cos(0), Math.log(1)

p File.basename("..", ".*"), File.basename(".", ".*"), File.basename("...", ".*"), File.basename(".a", ".*"), File.basename("a..", ".*"), File.basename("..b", ".*"), File.basename("a.", ".*")
%w[US-ASCII ASCII-8BIT EUC-JP Windows-1252 UTF-8].each { |en| p [File.join(*%w[a b].map { |s| s.dup.force_encoding(en) }).encoding, File.join("a".dup.force_encoding(en)).encoding] }
u = "あ"; ej = "あ".encode("EUC-JP"); bi = "\xff".b
[[u, "x"], ["x", u], [ej, "x"], [u, ej], [bi, "x"], [u, bi], [[], u], [u, []], ["a".encode("US-ASCII"), u], [u, ""], ["", ej]].each do |pa|
  p t { r = File.join(*pa); [r.encoding, r.bytesize] }
end
p File.join.encoding, File.join([]).encoding, File.join("a", ["b", ["c"]]).encoding

$VERBOSE = nil
Encoding.default_internal = "US-ASCII"
p :あ, :a, "あ"
p t { 1 + :あ }
Encoding.default_internal = "EUC-JP"
p :あ, "あ"
Encoding.default_internal = nil
p :あ, "あ"
