# A super that hands over a block of its own (`super(&nil)`, `super() {}`, `super {}`) does not use the
# method's block, so a call with a block warns under -w (CRuby's use_block); plain / zsuper / `&_` do use it.
$VERBOSE = true
$stderr = $stdout
class C0
  def f1 = nil
  def f2 = nil
  def f3 = nil
  def f4 = nil
  def f5 = nil
  def f6 = nil
end
class C1 < C0
  def f1 = super
  def f2 = super()
  def f3(&_) = super(&_)
  def f4 = super(&nil)
  def f5 = super() {}
  def f6 = super {}
end
C1.new.f1 {}
C1.new.f2 {}
C1.new.f3 {}
C1.new.f4 {}
C1.new.f5 {}
C1.new.f6 {}
