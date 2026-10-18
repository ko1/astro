# Refinements: undef in a refine block, used_modules order, import_methods of a C module, obj.method / instance_method /
# public_send under `using`, super_method of a refined method, bind of a refinement's method, a `using` inside eval,
# a refined private / protected method, &obj through #method_missing, Module.new { break } from inside a block,
# the refine-block constant / class-variable warning.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.sub(/0x\h+/, 'XX')}"; end
module NoPlus
  refine(String) { undef + }
end
module RA; refine(Object) { def ra = :ra }; end
module RB; refine(Object) { def rb = :rb }; end
class Foo; def b = "Foo#b"; end
module FooExt
  refine Foo do
    def z = "FooExt#z"
    private def b = "FooExt#b"
  end
end
class A; def b = "A"; end
module MA; R = refine(A) { def b = "M" + super }; end
module Up; refine(String) { def upcase = reverse }; end
module Priv; refine(Object) { def pm = :pm; private :pm }; end
class C; end
module Prot; refine(C) { def call_on(o) = o.foo; protected def foo = :foo }; end
class Client
  using NoPlus
  using RA
  using RB
  using FooExt
  using MA
  using Priv
  using Prot
  def self.run
    t(:undef) { "a" + "b" }
    t(:used) { Module.used_modules.first(4) }
    t(:method_z) { Foo.new.method(:z).call }
    t(:imeth_z) { Foo.instance_method(:z).bind(Foo.new).call }
    t(:psend_b) { Foo.new.public_send(:b) }
    t(:psend_z) { Foo.new.public_send(:z) }
    t(:super_method) { m = A.new.method(:b); [m.call, m.owner == MA::R, m.super_method.owner, m.super_method.call] }
    t(:um_super) { A.instance_method(:b).super_method.owner }
    t(:bind_other) { MA::R.instance_method(:b).bind(Object.new) }
    t(:priv_recv) { 42.pm }
    t(:priv_self) { pm }
    t(:prot) { C.new.call_on(C.new) }
  end
end
Client.run
t(:outside_z) { Foo.new.method(:z) }
t(:eval_using) { [eval(%{using Up; "ab".upcase}), "ab".upcase] }
t(:import_c) { begin; Module.new { refine(Integer) { import_methods Comparable } }; :no_error; rescue ArgumentError => e; e.class; end }
class MM; def method_missing(*) = proc { "mm" }; end
def call_blk(&b) = b.call
t(:mm_to_proc) { call_blk(&MM.new) }
def lm(&block) = Module.new { class_eval(&block) if block }
t(:break_in_block) { [1].map { lm { break :broken } } }
$stderr = $stdout
eval("module W; refine(String) { FOO = 1; @@w = 2 }; end", nil, "w.rb", 1)
