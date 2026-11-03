# One site, receivers of every cache kind (2026-11-03: korb_send_cached keys on the klass word, or the class itself
# for a class receiver, and picks the call by the cached kind). A class and its instance share the key. vs ruby.
class C
  def self.f = :cls
  def f = :inst
  def self.k(a = 1) = [:copt, a]
  attr_accessor :w
end
def call_f(x) = x.f
p [C, C.new, C, C.new.tap { def _1.f = :sing }, C].map { call_f(_1) }
class Integer; def f = :int; end
class String; def f(a = 2) = [:sopt, a]; define_method(:dm) { |x| [:dm, x] }; attr_writer :sw; def kw(a, k: 3) = [a, k]; end
class Array; private def pr = :priv; protected def pt = :prot; def callpt(o) = o.pt; end
def any_f(x) = x.f
p [1, "s", C, 2**70, :sym.to_s].map { any_f(_1) }
p ["a", "b"].map { _1.dm(9) }, ["a", +"b"].map { _1.sw = 4 }, ["a", "b"].map { _1.kw(1) }, ["a"].map { _1.kw(1, k: 5) }
p [[1], [2]].map { (_1.pr rescue $!.class) }, [1].callpt([2]), ([3].pt rescue $!.class)
def new_or_f(x) = x.new
p [C, Class.new(C), C].map { new_or_f(_1).class.superclass }
p self.to_s, self.inspect, [self, self].map(&:frozen?)
def self.mf = :main_sing
p mf, self.mf
module R; refine(String) { def f = :refined }; end
module U; using R; def self.t(x) = x.f; end
p U.t("x"), any_f("x"), [C.new, "y", 1].map { any_f(_1) }
class C; private_class_method :f; end
p [C, C.new].map { (call_f(_1) rescue $!.class) }
def raiser(x) = x.fetch(9)
3.times { begin; raiser([1]); rescue IndexError => e; p [e.class, e.backtrace_locations.first(2).map(&:lineno)]; end }
def raiser2(x) = x.fetch(:nope)
[{a: 1}, [1]].each { begin; raiser2(_1); rescue => e; p [e.class, e.backtrace_locations[0..1].map(&:lineno)]; end }
p [Comparable, Kernel, C].map { _1.name }, [3.0, 2**65, 1r].map { _1.class }
