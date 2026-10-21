# instance_eval(String) on a BasicObject-rooted receiver: no top-level constant fallback (CRuby: NameError), `::X` still works.
class B < BasicObject
  def t = ::Kernel.p((Object rescue :ne))
end
o = B.new
begin; o.instance_eval("Object"); rescue NameError => e; p e.message; end
o.t rescue p $!
class B; def u = instance_eval("Integer"); end
begin; o.u; rescue NameError => e; p e.message; end
p o.instance_eval("::Object") == Object
module NS
  class PO < BasicObject; end
  def self.t = (PO.new.instance_eval("Object") rescue [$!.class, $!.name])
end
p NS.t
