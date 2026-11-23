# warn の uplevel: self が BasicObject（Delegator）でも Kernel#warn の caller_locations が method_missing を経由しない（SimpleDelegator#respond_to?(m, true) の警告が呼んだ行に出る、11/23）
$stderr = $stdout
require "delegate"
class Foo; private def priv = 1; end
d = SimpleDelegator.new(Foo.new)
$VERBOSE = true
p d.respond_to?(:priv, true)
def a(u) = ::Kernel.instance_method(:warn).bind_call(self, "bc#{u}", uplevel: u)
def b(u) = a(u)
def c(u) = b(u)
[0,1,2,3,4].each { |u| c(u) }
def w(u) = warn("w#{u}", uplevel: u)
def x(u) = w(u)
[0,1,2,3].each { |u| x(u) }
def mm(u) = send(:w, u)
[0,1,2].each { |u| mm(u) }
class B < BasicObject
  def method_missing(m, *a, **k) = ::Kernel.instance_method(m).bind_call(self, *a, **k)
  def r(u) = warn("r#{u}", uplevel: u)
  def respond_to_missing?(m, ip) = r(3)
end
[0,1,2,3].each { |u| B.new.r(u) }
::Kernel.instance_method(:respond_to?).bind_call(B.new, :zz, true)
