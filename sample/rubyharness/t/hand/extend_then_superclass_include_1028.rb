# a module a singleton class extended stays in its ancestry when a superclass gains the module later
# (mkmf: `module MakeMakefile; extend self; end` then Object includes a module that privatizes its methods)
module MM
  def wc = :ok
  def w2 = super rescue :no_super
  extend self
end
m = Module.new { include(MM); private(*MM.public_instance_methods(false)) }
include m
p MM.wc, MM.w2
p MM.singleton_class.ancestors.take(6).map { _1.name || :anon }
p MM.method(:wc).owner
module Base; def hi = [:base]; end
module Ext; def hi = [:ext, *super]; end
o = Object.new
def o.hi = [:sing, *super]
class Object; include Base; end
o.extend(Ext)
p o.hi
x = Object.new.extend(Ext)
class Object; include Ext; end
p x.hi, x.singleton_class.ancestors.count(Ext)
