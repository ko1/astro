# 演算子で呼ぶ private / protected メソッド: レシーバが self なら通り、外からは NoMethodError
class C
  private def +(o) = [:plus, o]
  private def -@ = :uminus
  private def !() = :not
  private def ==(o) = :eq
  private def <(o) = :lt
  private def [](i) = [:aref, i]
  private def []=(i, v); end
  private def <<(o) = :shl
  private def %(o) = :mod
  private def /(o) = :div
  private def &(o) = :band
  protected def *(o) = [:mul, o]
  protected def >(o) = :gt
  def inside = [self + 1, -self, !self, self == 1, self < 1, self[2], (self[3] = 4), self << 5, self % 6, self / 7, self & 8, self * 9, self > 1]
  def other(o) = [o * 1, o > 2]
  def in_block = [1].map { self + 2 }
  def ne = (self != 1)
end
class D < C
  def sub(o) = [o * 3, o > 4]
end
class E; def try(o) = o * 1; end
def t(l)
  p [l, yield]
rescue NoMethodError => e
  p [l, e.class, e.message]
end
c = C.new
t(:plus)   { c + 1 }
t(:uminus) { -c }
t(:not)    { !c }
t(:eq)     { c == 1 }
t(:ne)     { c != 1 }
t(:lt)     { c < 1 }
t(:aref)   { c[1] }
t(:aset)   { c[1] = 2 }
t(:shl)    { c << 1 }
t(:mod)    { c % 1 }
t(:div)    { c / 1 }
t(:band)   { c & 1 }
t(:mul)    { c * 1 }
t(:gt)     { c > 1 }
t(:inside) { c.inside }
t(:other)  { c.other(C.new) }
t(:sub)    { D.new.sub(c) }
t(:e_try)  { E.new.try(c) }
t(:block)  { c.in_block }
t(:inner_ne) { c.ne }
t(:sort)   { [c, c].sort_by { 0 }.size }
t(:send)   { c.send(:+, 1) }
t(:ieval)  { c.instance_eval { self + 1 } }
t(:dm)     { C.define_method(:viadm) { self + 3 }; c.viadm }
class << C
  private def +(o) = :cplus
  def body = self + 1
end
t(:cls)    { C + 1 }
t(:clsin)  { C.body }
t(:top)    { self.then { 1 + 1 } }
