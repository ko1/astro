# `public :foo` over an inherited private foo is CRuby's ZSUPER entry: when the source is removed or undef'd the
# name stays listed but dispatch and instance_method fail, a re-def above reaches it again.  UnboundMethod#inspect
# shows the defining class through its own #inspect (EnvUtil.labeled_class).
class A; private def foo = 1; end
class B < A; public :foo; end
um = B.instance_method(:foo)
A.remove_method(:foo)
p((B.new.foo rescue [$!.class, $!.message]))
p((B.instance_method(:foo) rescue [$!.class, $!.message]))
p B.public_instance_methods(false), um.bind_call(B.new)
class A; def foo = 2; end
p B.new.foo, B.instance_method(:foo).owner

c1 = Class.new { private def foo; end }
c2 = Class.new(c1) { public :foo }
c3 = Class.new(c2) { def foo; end }
c1.class_eval { undef foo }
p c3.instance_method(:foo).super_method

a0 = Class.new { def bar(x = nil) = 0 }
a1 = Class.new(a0) { private def bar(x = nil) = 1 }
b = Class.new(a1) { public :bar }
a1.remove_method(:bar)
p b.new.bar, b.instance_method(:bar).owner == a0

lbl = Class.new { def self.inspect = "Lbl"; def baz = 3 }
puts lbl.instance_method(:baz).inspect.sub(/ \S+:\d+>\z/, ">")

# a top-level def's copy has no ancestor to lose: `public :m` at main keeps it
def pub_top = 3
public :pub_top
def other_top = 4
p Object.public_method_defined?(:pub_top), self.pub_top
