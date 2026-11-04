# Array#hash with the per-class "has its own #hash" answer cached by method_serial (2026-11-04): an element class gaining a
# #hash after the answer is cached (def, include, prepend, a singleton on one element, a subclass), losing it again
# (remove_method).  (A builtin's #hash redefined: CRuby's Array#hash ignores it, koruby calls it; not compared here.)
class K; attr_reader :v; def initialize(v) = @v = v; end
a1, a2 = [K.new(1), 2], [K.new(1), 2]
p a1.hash == a2.hash
class K; def hash = @v.hash; def eql?(o) = o.is_a?(K) && o.v == @v; end
p a1.hash == a2.hash, { a1 => :hit }[a2]
class K; remove_method :hash; end
p a1.hash == a2.hash
module HM; def hash = 42; end
class L; end
b1, b2 = [L.new], [L.new]
p b1.hash == b2.hash
class L; include HM; end
p b1.hash == b2.hash
class M; def hash = 1; end
module PM; def hash = 2; end
c1 = [M.new]; h0 = c1.hash
class M; prepend PM; end
p c1.hash == h0
class N; end
n = N.new; d1 = [n]; h1 = d1.hash
def n.hash = 99
p d1.hash == h1, d1.hash == [N.new].hash
class Sub < K; def hash = 7; end
p [Sub.new(1)].hash == [Sub.new(2)].hash
