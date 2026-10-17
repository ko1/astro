# public :m inside refine C for an inherited private m (2026-10-17)
class CowSuper; private; def moo() "Moo"; end; end
class Cow < CowSuper; end
module PublicCows; refine(Cow) { public :moo }; end
p((Cow.new.moo rescue $!.class))
using PublicCows
p Cow.new.moo
class A; private def a(b) = b; end
class B < A; public :a; end
module R; refine A do public :a end; end
using R
p B.instance_method(:a).arity, A.instance_method(:a).parameters, A.new.a(3)
