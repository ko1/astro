# Struct setter parameters, cvar through a frozen module, $$ read-only, $1.. in global_variables, ::X op-assign is Object's, A::B ||= on a truthy constant, recursive Range == / inspect (2026-10-18)
S = Struct.new(:a); p S.instance_method(:a=).parameters, S.instance_method(:a).parameters
def t; yield; rescue Exception => e; e.class; end
mod = Module.new; mod.class_variable_set(:@@foo, 1); mod.freeze
c = Class.new { include(mod) }
p t { c.class_variable_set(:@@foo, 2) }, t { c.class_eval("@@foo = 2") }, c.class_variable_get(:@@foo)
p t { eval("$$ = 5") }, t { eval("$1 = 5") }
gv = global_variables; p gv.include?(:$1)
/(\w)(\d)?(.)(.)(.)(.)(.)(.)(.)(.)(\d)?(.)/ =~ "globalglobalglobal"
g2 = global_variables - gv; p g2.include?(:$1), g2.include?(:$2), g2.include?(:$11), g2.include?(:$12), g2.size
class Foo; Bar = true; end; p(Foo::Bar ||= 42); p Foo::Bar
class Foo2; p(::Top1 ||= 7); end; p ::Top1, Foo2.const_defined?(:Top1, false)
class CR < Range; def <=>(o) = true; end; x = CR.allocate; x.send(:initialize, x, 1); y = CR.allocate; y.send(:initialize, y, 1); p x == y, x.eql?(y), x.inspect
class Foo3; Bar = false; end; Foo3::Bar ||= 2; p Foo3::Bar; Q = 1; Q += 1; p Q
