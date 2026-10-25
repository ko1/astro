# eval under a binding taken in a compact `class A::B::C` searches C and the top level only, as code written there does
# (AR's fixture ERB renders with such a binding: `File` is ::File, not A::B::File) (2026-10-24).
require "erb"
module A; module B; class File; end; X = 1; end; end
class A::B::C
  def self.mk = Class.new { def gb = binding; def x = (defined?(X)).inspect; def f = File.name }
  def plain_x = (defined?(X)).inspect
  def plain_f = File.name
  def bind = binding
end
module A
  module B
    class D
      def bind = binding
    end
  end
end
k = A::B::C.mk.new
b = k.gb
p eval("defined?(B)", b), eval("defined?(X)", b), eval("File.name", b), k.x, k.f
o = A::B::C.new
p o.plain_x, o.plain_f, eval("defined?(X)", o.bind), eval("File.name", o.bind)
p ERB.new("<%= File.name %> <%= defined?(X).inspect %>").result(o.bind)
d = A::B::D.new.bind
p eval("defined?(X)", d), eval("File.name", d), ERB.new("<%= File.name %>").result(d)
