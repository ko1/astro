# is_a? / kind_of? / `when Klass` answered from the classes' superclass tables (2026-11-05): deep chains, modules
# (still the MRO walk), singleton classes, subclasses made later, anonymous classes collected, the builtin hierarchy.
class A; end
class B < A; end
class C < B; end
module M; end
class D < C; include M; end
d = D.new
p [d.is_a?(A), d.is_a?(B), d.is_a?(C), d.is_a?(D), d.is_a?(M), d.is_a?(String), d.kind_of?(Object), d.is_a?(BasicObject)]
p [B.new.is_a?(C), A.new.is_a?(B), C.new.is_a?(A)]
def kind(o) = case o when D then :d when C then :c when B then :b when A then :a when M then :m else :other end
p [D.new, C.new, B.new, A.new, Object.new.extend(M), 1, "s"].map { |o| kind(o) }
s = C.new
def s.x = 1
p [s.is_a?(C), s.is_a?(A), s.is_a?(D), kind(s), s.singleton_class.is_a?(Class)]
chain = (1..40).inject(A) { |k, _| Class.new(k) }
deep = chain.new
p [deep.is_a?(A), deep.is_a?(B), deep.is_a?(chain), deep.is_a?(chain.superclass), kind(deep)]
E = Class.new(C)
p [E.new.is_a?(C), E.new.is_a?(B), kind(E.new)]
200.times { |i| k = Class.new(B); o = k.new; raise "bad #{i}" unless o.is_a?(A) && !o.is_a?(C) && kind(o) == :b }
GC.start
p [D.new.is_a?(B), kind(D.new)]
p [1.is_a?(Integer), 1.is_a?(Numeric), 1.is_a?(Comparable), 1.5.is_a?(Integer), [].is_a?(Enumerable), File.new(__FILE__).is_a?(IO)]
p [StandardError.new.is_a?(Exception), ArgumentError.new.is_a?(StandardError), Class.is_a?(Module), Class.new.is_a?(Module)]
err = begin; raise ArgumentError, "x"; rescue StandardError => e; e.class; end
p err, (begin; raise TypeError; rescue ArgumentError, TypeError => e; e.class; end)
