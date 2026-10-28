# eval("def ...", binding) where the binding was taken in a block instance_exec / class_exec runs: the def lands where
# that exec puts it (ruby-hl7's Segment.new { |s| ... } evals method_missing into blk.binding under RSpec's instance_exec)
class Ex; end
o = Ex.new
b = o.instance_exec { binding }
eval("def a2; end", b)
p o.singleton_methods, Ex.instance_methods(false)
class Seg
  def initialize(&blk)
    eval("def mm; :mm; end", blk.binding)
    yield self
    p (class << eval("self", blk.binding); self; end).instance_methods(false)
    eval("class << self; remove_method :mm; end", blk.binding)
  end
end
o2 = Ex.new
o2.instance_exec { Seg.new { |s| } }
p o2.singleton_methods
k = Class.new
k.class_exec { eval("def ce; :ce; end", binding) }
p k.instance_methods(false)
o3 = Ex.new
o3.instance_exec { [1].each { eval("def nested; end", binding) } }
p o3.singleton_methods
pr = proc { }
o4 = Ex.new
o4.instance_exec(&pr)
eval("def after_exec; end", pr.binding)
p o4.singleton_methods, Object.private_method_defined?(:after_exec)
