# a bare local_variables calls a class's own #local_variables (irb Context: a local beats a command alias)
class Ctx
  def local_variables = [:mine]
  def t(a) = (b = 1; local_variables)
end
p Ctx.new.t(0)
def u(a) = (b = 2; [1].each { |c| p local_variables }; local_variables)
p u(1)
p local_variables.include?(:x); x = 1
o = Object.new
def o.local_variables(*) = :sing
p o.instance_eval { local_variables }
p o.instance_eval("local_variables")
class Ctx2; private def local_variables = super + [:extra]; def t = (q = 1; local_variables); end
p Ctx2.new.t
b = 5; p binding.eval("local_variables").include?(:b), eval("local_variables").first(3)
