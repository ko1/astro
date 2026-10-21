# super inside a block of a refinement method (self is the refined class's, not the refinement module's),
# and a refined module's method bound onto an object without the module (its super reaches the module).
class C; def foo(*a) = [:foo, *a]; end
module R; refine C do; def foo(*a); tap { return super(:ref, *a) }; end; end; end
module M; def m = [:M]; end
module RM; refine M do; def m = [:RM, *super]; end; end
using R
using RM
p C.new.foo(1)
p M.instance_method(:m).bind_call(Object.new)
class K; include M; end
p K.new.m
module N; def n = super rescue $!.class; end
class A; def n = :a; end
class B < A; include N; end
p B.new.n
p (Object.new.instance_eval { 1.then { super() } } rescue $!.class)
