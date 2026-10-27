# 2026-10-28 (c): instance_eval / class_eval / module_eval(String) hand koruby's hidden caller binding only
# to the builtin; a receiver's own method gets what was written, and a prepended wrapper's super evals in its scope
class Dsl
  def instance_eval(s) = "own:#{s}"
  def class_eval(s, f = nil) = "cown:#{s}:#{f}"
  def t = [instance_eval("2"), class_eval("y")]
end
d = Dsl.new
p((d.instance_eval("1+1") rescue $!.class))
p((d.class_eval("x", "f") rescue $!.class))
p((d.t rescue $!.class))
module M
  Y = 2
  def self.t(o) = (o.instance_eval("Y") rescue $!.class)
  def self.u = (z = 5; [Object.new.instance_eval("z + Y"), String.class_eval("Y"), String.module_eval("z")])
end
p M.u
module Hook
  def instance_eval(*a, &b) = (p a.size; super)
end
Object.prepend(Hook)
p M.t(Object.new)
p 1.instance_eval("self + 1")
begin; Object.new.class_eval("1"); rescue NoMethodError => e; p e.message; end
