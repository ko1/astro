# A top-level def is a private method of Object (2026-11-03: it is in Object's own table, no longer a global
# function table that reflection and lookups consulted on the side). vs ruby.
def tf(a = 1) = [:tf, a]
p method(:tf).owner, method(:tf).call(2), Object.instance_method(:tf).owner, Object.private_method_defined?(:tf)
p Object.private_instance_methods(false).include?(:tf), Object.instance_methods.include?(:tf), private_methods.include?(:tf)
p Object.new.send(:tf, 4), (Object.new.tf rescue $!.class), 1.send(:tf, 5), "s".send(:tf), (public_send(:tf) rescue $!.class)
class C; def go = tf(6); end
p C.new.go, C.instance_method(:tf).owner, C.new.method(:tf).owner, C.private_method_defined?(:tf)
class B < BasicObject; def go = (tf rescue :no_tf); def method_missing(m, *) = [:mm, m]; end
p B.new.go, (BasicObject.instance_method(:tf) rescue $!.class)
def test(*) = :my_test
p test(1), method(:test).owner, C.new.instance_eval { test(2) }
def format(*) = :my_format
p format("%d", 1), [1].map { format("x") }
eval("def ev_def = :ev"); p ev_def, Object.private_method_defined?(:ev_def)
o = Object.new; o.instance_eval { def ie_def = :ie }; p o.ie_def, Object.private_method_defined?(:ie_def), o.singleton_methods
3.times { |i| eval("def gen#{i} = #{i}") }; p [gen0, gen1, gen2]
public
def pubdef = :pub
p Object.public_method_defined?(:pubdef), Object.new.pubdef
private
def tf(a = 9) = [:tf2, a]
p tf, C.new.go, method(:tf).call
class Object; remove_method :tf; end
p (tf rescue $!.class), (C.new.go rescue $!.class), Object.private_method_defined?(:tf)
def tf(a = 0) = [:tf3, a]
p tf, C.new.go
class Object; undef_method :tf; end
p (tf rescue $!.class)
f = "#{__dir__}/toplevel_def_object_1103_w.tmp.rb"
File.write(f, "def wrapped_def = :w\np [self.class, Object.private_method_defined?(:wrapped_def)]\n")
load(f, true); p Object.private_method_defined?(:wrapped_def), (wrapped_def rescue $!.class)
load(f); p wrapped_def
File.delete(f)
def kw_top(a, k: 2) = [a, k]
p kw_top(1), kw_top(1, k: 3), C.new.instance_eval { kw_top(4, k: 5) }
def blk_top = yield(7)
p blk_top { _1 * 2 }, C.new.instance_eval { blk_top { _1 + 1 } }
def rec(n) = n < 1 ? 0 : 1 + rec(n - 1)
p rec(100), Object.instance_method(:rec).arity
