# `return` in a block inside a define_method body (written in a class body) returns from that method, whether the
# block is yielded (it returned from the yielding method instead) or called (LocalJumpError); a class body block's
# return with no define_method on the way out is a LocalJumpError, as in CRuby.
class C
  def jy1 = yield
  def jy2(&b) = b.call
  define_method(:jy3) { |&b| b.call }
  define_method(:u1) { jy1 { return :u1 }; :no }
  define_method(:u2) { jy2 { return :u2 }; :no }
  define_method(:u3) { jy3 { return :u3 }; :no }
  def u4 = (jy3 { return :u4 }; :no)
end
c = C.new
%i[u1 u2 u3 u4].each { |m| p [m, (c.send(m) rescue $!.class)] }
class D
  define_method(:nest) { [1].each { [2].each { return :deep } }; :no }
  define_method(:direct) { return :direct; :no }
  p((begin; [1].each { return :cls }; rescue LocalJumpError => e; [e.class, e.reason]; end))
end
p D.new.nest, D.new.direct
pr = D.class_eval { proc { return 1 } }
p((pr.call rescue $!.class))
# reached by super (rspec's match_when_negated override): the body's `return` ends that method
class Base; def chk(x) = :base; end
class Sub < Base
  def self.over(&b) = define_method(:chk) { |x| super(x); b.call(x) }
  blk = proc { |x| return :early if x > 1; :late }
  define_method(:chk2, &blk)
end
module Mix; def chk3(x) = (return :early if x > 1; :late); end
p Sub.new.chk2(1), Sub.new.chk2(5)
class Sub2 < Sub; def chk2(x) = super; end
p Sub2.new.chk2(1), Sub2.new.chk2(7)
