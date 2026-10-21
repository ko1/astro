# super inside obj.instance_eval { } checks self against the method's class; a module's method names the class it was called through.
module M
  def foo = Object.new.instance_eval { super() }
  def ok(o) = o.instance_eval { super(o) }
end
class P; def ok(o) = :parent_ok; end
class C < P; include M; end
begin; C.new.foo; rescue => e; p e.class, e.message; end
p C.new.ok(C.new)
p C.new.instance_eval { ok(self) }
class D; def bar = Object.new.instance_eval { super() }; end
begin; D.new.bar; rescue => e; p e.class, e.message; end
