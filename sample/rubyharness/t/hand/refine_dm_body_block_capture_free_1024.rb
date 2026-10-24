# A block written in a define_method'd body that captured no locals, yielded by a method of another (unrefined) module:
# it runs under the body's lexical refinements (sequel's minitest `it { assert_raises { 1.sx } }`; koruby lost the set
# because the body proc's PREV is a stale frame sentinel)
module SS; private def SX(*a) = [:sx, a]; end
module SR; refine(Object) { send(:import_methods, SS) }; end
module Asserts
  def ar(*exp)
    begin
      yield
    rescue *exp => e
      return [:raised, e.class]
    end
  end
  def ay = yield
  def ay2(x) = [x, yield]
end
def describe(&b) = Class.new.tap { _1.include(Asserts); _1.class_eval(&b) }
class Class; def it(n, &b) = define_method(n, &b); end
if true
  using SR
  k = describe do
    it(:t1) { ay { SX(1) } }
    it(:t2) { ar(NoMethodError) { SX(2) } }
    it(:t3) { |a = 3| ay2(a) { ay { SX(a) } } }
  end
  o = k.new
  p((o.t1 rescue $!.class), (o.t2 rescue $!.class), (o.t3 rescue $!.class))
  GC.start
  p((o.t1 rescue $!.class))
end
k2 = Class.new { include Asserts; define_method(:u) { ay { SX(0) } } }
p((k2.new.u rescue $!.class))
# a Proc made under the set and handed on as `&pr` between two unrefined methods (no set swap marks its yields)
class Wrap; def initialize(t) = @t = t; def go = yield_it(&@t); def yield_it = yield; def call = @t.call; end
if true
  using SR
  k3 = Class.new do
    define_method(:a) { Wrap.new(proc { SX(1) }).go }
    define_method(:c) { Wrap.new(proc { SX(3) }).call }
    def d = Wrap.new(proc { SX(4) }).go
  end
  o3 = k3.new
  %i[a c d].each { |m| p((o3.send(m) rescue $!.class)) }
end
