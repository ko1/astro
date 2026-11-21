# private / public / protected / define_method are main's (and Module's): inside another object's method they are NameError (were found on Kernel)
class C; def bar; private; end; def baz; public; end; def q; module_function; end; end
[:bar, :baz, :q].each { |m| begin; C.new.send(m); p :ok; rescue => e; p e.class, e.message; end }
class D; def self.m; private; end; end
begin; p D.m; rescue => e; p e.class, e.message; end
def top; private; end
begin; p top; rescue => e; p e.class, e.message; end
TOPLEVEL_BINDING.eval("private; def tb_x = 1")
p Object.private_method_defined?(:tb_x)
p Kernel.send(:protected), Kernel.send(:public, :puts) rescue p $!
module M; protected def mm = 1; end
p M.protected_instance_methods
o = Object.new
p((o.instance_eval { private } rescue $!.class))
p((o.instance_eval { define_method(:x) {} } rescue $!.class))
p((eval("public", o.instance_eval { binding }) rescue $!.class))
p self.private_methods(false).sort.first(10) rescue p $!
p Object.new.respond_to?(:private, true), self.respond_to?(:private, true), self.respond_to?(:define_method, true)
