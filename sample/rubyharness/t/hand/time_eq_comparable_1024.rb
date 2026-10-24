# Time#== is Comparable#==: a Time-like object is equal when its <=> says 0 (ActiveSupport's TimeWithZone, a
# BasicObject delegator) — koruby answered false for every non-Time.  #eql? stays Time-only; a raising <=> propagates.
class TW
  def initialize(t) = @t = t
  def <=>(o) = @t <=> o
end
class TW2 < BasicObject
  def initialize(t) = @t = t
  def <=>(o) = @t <=> o
  def method_missing(m, *a) = @t.__send__(m, *a)
end
class Boom; def <=>(o) = raise("boom"); end
e = Time.at(100)
p e == TW.new(Time.at(100)), e == TW.new(Time.at(101)), e.eql?(TW.new(Time.at(100))), e == TW2.new(Time.at(100))
p((e == Boom.new rescue [$!.class, $!.message]), e == 100, e == "x", e == nil, e == Time.at(100), e.eql?(Time.at(100)))
