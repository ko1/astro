# check_funcall asks an overridden respond_to? first (arity check), class label via #to_s in FrozenError / clone(freeze:), singleton meta chain freezes, singleton_methods(false) only the own singleton, methods(false) with extend, method_missing argument checks, Range#step via #+ for objects, singleton_method excludes superclass prepends (2026-10-18)
def t = (yield rescue $!)
p1 = Object.new; called = []
p1.singleton_class.class_eval { define_method(:to_ary) { called << [:to_ary]; called } }
[[p1]].flatten; p called
called = []
p1.singleton_class.class_eval { define_method(:respond_to?) { |*a| called << [:respond_to?, *a]; false } }
[[p1]].flatten; p called
p2 = Object.new; c2 = []
p2.singleton_class.class_eval { define_method(:respond_to?) { |a, priv = false| c2 << [:respond_to?, a]; false } }
[[p2]].flatten; p c2
p3 = Object.new
p3.singleton_class.class_eval { define_method(:respond_to?) { |a, b, c| false } }
p t { [[p3]].flatten }
p4 = Object.new; def p4.respond_to_missing?(m, priv) = m == :to_ary; def p4.method_missing(m, *a) = m == :to_ary ? [1, 2] : super
p t { [[p4]].flatten }, t { [p4].flatten(1) }
p5 = Object.new; def p5.respond_to_missing?(m, priv) = true
p t { [[p5]].flatten }.map(&:class)
p6 = Object.new; def p6.method_missing(m, *a) = m == :to_ary ? [3] : super
p t { [[p6]].flatten }
p7 = Object.new; def p7.respond_to?(m, priv = false) = true
p t { [[p7]].flatten }.map(&:class)
p8 = Object.new; def p8.respond_to?(m, priv = false) = true; def p8.method_missing(m, *a) = m == :to_ary ? [8] : super
p t { [[p8]].flatten }
x = Object.new; xs = x.singleton_class; xxs = xs.singleton_class; xxxs = xxs.singleton_class; x.freeze; p xs.frozen?, xxs.frozen?, xxxs.frozen?
def labeled(name) = Class.new { define_singleton_method(:name) { name }; define_singleton_method(:to_s) { name }; define_singleton_method(:inspect) { name } }
kl = labeled("Cテスト"); kl.attr_accessor :foo; p t { kl.new.freeze.foo = 1 }.message.split(":").first, t { Object.new.clone(freeze: labeled("Pz").new) }, t { 1.clone(freeze: labeled("Q").new) }, t { [].clone(freeze: 3) }
c = Class.new; def c.foo; end; cs = c.singleton_class; p cs.singleton_methods(false), c.singleton_methods, c.singleton_methods(false); cs.singleton_class; p cs.singleton_methods(false)
m = Module.new { def m1; end; private def mp; end }; o = Object.new; o.extend(m); def o.s; end; p o.public_methods(false).sort, o.methods(false).sort, o.private_methods(false).include?(:mp), o.singleton_methods(false), o.singleton_methods.sort
p t { 1.instance_eval { method_missing } }, t { 1.instance_eval { method_missing("x") } }, t { Object.new.__send__(:method_missing, 3) }
class MyInteger; def initialize(n); @num = n; end; def to_int; @num; end; def <=>(n); @num <=> n.to_int; end; def <=(n); @num <= n.to_int; end; def +(n); MyInteger.new(@num + n.to_int); end; end
n = 0; Range.new(MyInteger.new(1), MyInteger.new(9)).step(2) { |x| n += x.to_int }; p n, ("a".."e").step(2).to_a, (:a..:e).step(2).to_a
sc = Class.new { def self.t = :t }; c = Class.new(sc) { singleton_class.prepend(Module.new { def bar = :bar }); extend(Module.new { def quux = :quux }); def self.baz = :baz }
p c.singleton_method(:bar).call, c.singleton_method(:baz).call, c.singleton_method(:quux).call, t { c.singleton_method(:t) }.class
c2 = Class.new(c); p t { c2.singleton_method(:bar) }.class, t { c2.singleton_method(:baz) }.class, t { c2.singleton_method(:quux) }.class

p9 = Object.new; def p9.respond_to_missing?(m, priv) = true; def p9.method_missing(m, *a) = super
p t { [p9].flatten }.class
p10 = Object.new; def p10.method_missing(m, *a) = super
p t { [p10].flatten }.size
