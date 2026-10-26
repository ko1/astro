p self.singleton_methods, singleton_class.private_instance_methods(false).sort
def foo = 1
private :foo
p Object.private_method_defined?(:foo)
public
def bar = 2
p Object.public_method_defined?(:bar)
private
def baz = 3
p Object.private_method_defined?(:baz)
public
define_method(:dm) { 4 }; p dm
p method(:private).owner == singleton_class
module Rf; refine(String) { def zz = 1 }; end
using Rf; p "x".zz
puts (Object.instance_methods + Object.private_instance_methods).map(&:to_s).grep(/\A(define_method|private|protected|public|refine|using)\z/).sort
