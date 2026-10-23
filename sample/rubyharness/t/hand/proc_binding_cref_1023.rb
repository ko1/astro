# Proc#binding (and binding) has the class the block was written in: a block in a class body, a define_method body
# (whose definer returned) and blocks in it — constants and @@cvars of an eval through it resolve there (power_assert).
class K
  @@c = 2
  INNER = :inner
  class Sub; end
  def self.t(&b) = b
  B = t { 1 }
  def m = proc { 2 }
end
b = K::B.binding
p (b.eval("@@c") rescue $!.message), (b.eval("INNER") rescue $!.message), (b.eval("Sub") rescue $!.message), b.eval("self")
class K2
  @@c = 2
  INNER = :inner
  def self.t(&b) = define_method(:x, &b)
  t do
    a = 0
    r = []
    r << (eval("@@c") rescue $!.message)
    r << (binding.eval("@@c") rescue $!.message)
    r << (binding.eval("INNER") rescue $!.message)
    r << (proc { a }.binding.eval("@@c") rescue $!.message)
    r << (@@c rescue $!.message)
    r
  end
end
p K2.new.x
