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
def t = (yield rescue $!)
M = Module.new
p t { self.using M }
class Foo; def go = (using M); end; p t { Foo.new.go }
p t { eval("module MM; $main_self.send(:using, M); end") } if ($main_self = self)
p t { eval("module MM2; Module.new.send(:using, M); end") }
p t { Object.new.instance_eval { using M } }
