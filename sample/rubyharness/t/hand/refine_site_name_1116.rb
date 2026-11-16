# REFSITE: sends of names no refinement defines, at sites under `using`, vs CRuby
module NR
  refine Numeric do
    def x_min = -self
    def hello = :refined_hello
  end
end
class Foo
  def bar = :bar
  def x_min = :foo_x_min
  def to_s = "Foo!"
  private def priv = :priv
end
module Late; end

module Body
  using NR
  def self.run(o, n)
    r = []
    3.times do
      r << n.x_min << n.abs << n + 1 << o.bar << o.x_min
      r << n.send(:x_min) << n.public_send(:x_min) << n.__send__(:hello)
      r << [n, 2].map(&:x_min) << n.respond_to?(:x_min) << (n.method(:x_min).call rescue :nomethod)
      r << o.respond_to?(:priv) << (o.priv rescue :private_err) << "#{o}" << [n].sum
    end
    r
  end
  def self.late(n) = (n.late_m rescue :nomethod)
  def self.plain(n) = n.succ
end

p Body.run(Foo.new, 5)
p Body.run(Foo.new, 2.5)
p Body.late(3)
p Body.plain(3)
# a refinement defined after the sites ran: same sites must now see it
module NR
  refine Integer do
    def late_m = :late_refined
    def succ = :refined_succ
  end
end
p Body.late(3)
p Body.plain(3)
p 3.succ
# a class gaining a method of a refined name later
class Foo
  def hello = :foo_hello
end
module Body2
  using NR
  def self.go(o) = [o.hello, 1.hello, o.bar]
end
p Body2.go(Foo.new)
p (1.x_min rescue :outside)
# a Ruby method defined outside any `using`, called from a refined site: its body must not see the caller's refinements
module HR2
  refine Hash do
    def [](k) = "refined[#{k}]"
  end
end
class Plain2
  def get(h) = h[:a]
  def via_cfunc(h) = [h].map { |x| x[:a] }
end
pl2 = Plain2.new
hh = { a: 1 }
p pl2.get(hh)
using HR2
class Refined2
  def get(h) = h[:a]
  def call_plain(o, h) = [o.get(h), o.via_cfunc(h), h.fetch(:a), h.size]
end
rf2 = Refined2.new
3.times { p [pl2.get(hh), rf2.get(hh), rf2.call_plain(pl2, hh)] }
