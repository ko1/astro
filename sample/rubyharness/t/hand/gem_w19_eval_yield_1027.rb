# flipper (2026-10-27): yield / block_given? / defined?(yield) in eval(String) / Binding#eval reach the binding's method's block
def m1 = eval("yield 3")
p m1 { _1 * 2 }
class C
  def m2(&b) = eval("yield 4")
  def m3 = eval("[1].map { |x| yield x }")
  def m4 = instance_eval("yield 5")
end
p C.new.m2 { _1 + 1 }, C.new.m3 { _1 + 10 }
p((C.new.m4 { _1 } rescue $!.class))
def a1 = [1, 2].map { |x| eval("yield x") }
p a1 { _1 * 10 }
def a2
  b = binding
  b.eval("yield 7")
end
p a2 { _1 + 1 }
def a3(*r) = eval("yield(*r)")
p a3(1, 2) { |x, y| [y, x] }
def a4 = eval("yield 1, k: 2")
p a4 { |x, k:| [x, k] }
def a5 = eval("eval('yield 9')")
p a5 { _1 }
def a6 = eval("yield")
p((a6 rescue $!.class))
def a7 = eval("proc { yield 4 }")
pr = a7 { _1 * 3 }
p((pr.call rescue $!.class))
class K
  define_method(:dm) { eval("block_given?") }
  def b1 = eval("[block_given?, defined?(yield)]")
  def b2 = eval("1.then { yield 2 }")
end
p K.new.dm, K.new.b1, K.new.b1 {}, K.new.b2 { _1 + 1 }
def a9 = eval("x = 1; [x].each { |y| yield y + x }; :done")
p a9 { p _1 }
def a10(&blk) = eval("yield 3")
p a10 { _1 * 2 }
def a11 = 3.times.map { |i| eval("block_given? && yield(i)") }
p a11 { _1 * 5 }
p(begin; eval("class K2; eval('yield'); end"); rescue SyntaxError; :syntax; end)
