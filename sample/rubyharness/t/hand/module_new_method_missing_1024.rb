# `M.new` on a module that does not define it is a miss like any other: the module's own #method_missing takes it
# (ActiveSupport's DeprecatedConstantProxy is a Module forwarding to the new constant; grape's Grape::Path, AS's
# LoadInterlockAwareMonitor).  Without one it is still "undefined method 'new' for module".
class Prox < Module
  def initialize(t) = @t = t
  instance_methods.each { |m| undef_method m unless /^__|^object_id$/.match?(m) }
  def inspect = "P(#{@t})"
  private def method_missing(...) = @t.__send__(...)
end
P = Prox.new(Array)
p P.new(2), P.new(2) { |i| i * 3 }, P.name, P[1, 2]
p P.send(:new, 1), P.public_send(:new, 1) { 7 }
Q = Module.new
def Q.method_missing(m, *a, &b) = [:mm, m, a, b&.call]
p Q.new(1), Q.new { 2 }
module R; end
p((R.new rescue [$!.class, $!.message]))
