# Array - & | union intersection difference intersect?: #hash only above 16 elements, once an element (CRuby) (2026-10-24).
class Q
  $h = 0
  def initialize(v) = (@v = v)
  attr_reader :v
  def hash = ($h += 1; @v.hash)
  def eql?(o) = o.is_a?(Q) && o.v == @v
  def inspect = "Q#{@v}"
end
class NoHash
  def hash = raise("hashed")
  def eql?(o) = equal?(o)
end
def cnt = ($h = 0; r = yield; [r, $h])
a = [Q.new(1), Q.new(2), Q.new(3), Q.new(2)]
b = [Q.new(2), "", Q.new(3)]
big = (1..20).map { Q.new(_1) } + [Q.new(5)]
big2 = (10..30).map { Q.new(_1) }
p cnt { a - b }, cnt { a & b }, cnt { a | b }, cnt { a.intersect?(b) }, cnt { a.difference(b, [Q.new(1)]) }
p cnt { a.union(b, [Q.new(9)]) }, cnt { a.intersection(b, [Q.new(3)]) }, cnt { a.intersection }
p cnt { big - b }, cnt { big & b }, cnt { (big | b).size }, cnt { (big - big2).size }, cnt { big.intersect?(big2) }
p cnt { (big & big2).size }, cnt { big.union(big2, b).size }, cnt { big.difference(big2, b).size }, cnt { big.intersection(big2, big).size }
n = NoHash.new
p ([n, 1] - [""]).map(&:class), ([n] & [n]).map(&:class), ([n] | [1]).map(&:class), [n].intersect?([n]), [n, 2].difference([3], [n])
p((([n] * 20) - ([n] * 20) rescue $!.message))
s = "k"; r = ([s] * 17) | ([s.dup] * 17); p r.size, r[0].equal?(s), r[0].frozen?
p [0.0, -0.0, 1, 1.0] - [-0.0], [1, 1.0, 2] & [1.0], (1..40).to_a - (5..40).to_a
