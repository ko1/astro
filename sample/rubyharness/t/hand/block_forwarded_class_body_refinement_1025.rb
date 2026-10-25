# a block written in a class body after its `using`, forwarded through another method into define_method, runs refined
# (minitest-spec it / sorbet method_patches)
module R2; refine Method do; def arity = [:r, super]; end; end
class Base; def self.it(n, &b) = define_method("test_#{n}", &b); end
class T3 < Base
  using R2
  def x(a) = 1
  it(:a) { method(:x).arity }
  it(:b) { m = method(:x); [1].map { m.arity }.first }
  define_method(:c) { method(:x).arity }
end
p T3.new.test_a, T3.new.test_b, T3.new.c
