# A module that includes Kernel, extended into a class, must not put Kernel ahead of Module in the singleton's
# ancestry (2026-11-05): CRuby skips what the superclass chain already has at extend time, so `define_method`
# inside module_exec stays Module#define_method (sorbet-runtime's T::Props::CustomType; ruby-lsp redefined
# Object#dup).  What the superclass gains only after the extend still stays (mkmf's `extend self`).
module CT
  include Kernel
end
class E
  extend CT
  def dup = :e_dup
end
p E.singleton_class.ancestors.take_while { |m| m != Class }.include?(Kernel)
p E.method(:define_method).owner
E.module_exec { define_method(:dup) { :wrapped } }
p E.new.dup, E.instance_method(:dup).owner
p [1].dup, Array.instance_method(:dup).owner
module Later
  def later_m = :later
end
class F
  extend Later
end
Object.include(Later)
p F.singleton_class.ancestors.take_while { |m| m != Class }.include?(Later), F.later_m
module CT2
  include Comparable
  include Kernel
end
o = Object.new
o.extend(CT2)
p o.singleton_class.ancestors[1, 2], o.method(:dup).owner
