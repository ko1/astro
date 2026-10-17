# Module: dup keeps a Module subclass, initialize_copy needs the same class, invalid attr NameError#name, frozen module private/deprecate_constant (2026-10-18)
def t = (yield rescue $!)
m = Class.new(Module) { def initialize_copy(other); end }.new.dup
cp = Module.instance_method(:initialize_copy)
p t { cp.bind_call(m, Module.new) }
%w[foo= foo? @foo @@foo $foo].each { |n| e = t { Module.new { attr_accessor n.to_sym } }; p [e.class, (e.name.to_s rescue nil)] }
c1 = Class.new
p t { c1.const_set(:foo, 1) }, t { c1.const_set("bar", 1) }, t { c1.const_set(1, 1) }
p t { c1.const_set("X\u3042".encode("utf-16be"), 1) }.class
m2 = Module.new { def bar; end }.freeze
p t { m2.module_eval { def foo; end } }.class, t { m2.__send__(:private, :bar) }.class
c = Class.new { const_set(:A, 1); private_constant :A }.freeze
p t { c.class_eval { public_constant :A } }.class
c = Class.new { const_set(:A, 1) }.freeze
p t { c.class_eval { deprecate_constant :A } }.class
mm = Module.new; mm.set_temporary_name(n = "fake_name"); n.upcase!; p mm.name, t { mm.name.upcase! }
mc = Class.new(Module); m = mc.new; p m.dup.class == mc, m.clone.class == mc, Module.new.dup.class, Comparable.dup.class; def m.x = 1; p m.dup.class == mc, m.clone.x
rc = Class.new(Range); r = rc.new(1, 2); p r.clone.class == rc, r.dup.class == rc, r.clone.frozen?
