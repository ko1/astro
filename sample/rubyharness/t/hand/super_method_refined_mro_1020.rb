# #super_method through refinements of modules up the chain (the refinements active where the method was written),
# an UnboundMethod of a refined definition walks its class's chain, a module prepended twice is met twice (no loop),
# and #unbind keeps a super_method's owner
module G1020; def a = "G" + super; end
class BasicObject; def a1020 = "B"; end
module F1020; include G1020; def a = "F" + super; end
class A1020; def a = "A" + a1020; end
class B1020 < A1020; include F1020; end
module R1020; refine(F1020) { def a = "R" + super }; end
using R1020
o = B1020.new
p o.a
[o.method(:a), B1020.instance_method(:a)].each do |m|
  chain = []
  while m && chain.size < 10
    chain << m.owner
    m = m.super_method
  end
  p chain
end
p o.method(:a).unbind.super_method == o.method(:a).super_method.unbind

module M1020; def m = [:M, *super]; end
class C1020; prepend M1020; def m = [:C]; end
class SC1020 < C1020; prepend M1020; def m = [:SC, *super]; end
p SC1020.new.m
[SC1020.new.method(:m), SC1020.instance_method(:m)].each do |m|
  chain = []
  while m && chain.size < 10
    chain << m.owner
    m = m.super_method
  end
  p chain
end
sm = SC1020.new.method(:m).super_method.super_method
p sm.owner, sm.unbind.owner, sm.unbind.super_method&.owner

module RM1020; refine(M1020) { def m = [:R, *super] }; end
using RM1020
m = SC1020.new.method(:m); chain = []
while m && chain.size < 10
  chain << (m.owner.respond_to?(:target) ? [:ref, m.owner.target] : m.owner)
  m = m.super_method
end
p chain, SC1020.new.m
