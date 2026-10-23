# super(a, ...) with any number of plain args (node_super_n) and yield with 0 / 1 / n values at the method top level and inside blocks
class A
  def m0 = [:a0]
  def m1(a) = [:a1, a]
  def m3(a, b, c) = [:a3, a, b, c]
  def m5(a, b, c, d, e) = [:a5, a, b, c, d, e]
  def mb(a) = [:ab, a, block_given? ? yield : nil]
  def opt(a, b = 2, *r) = [:opt, a, b, r]
end
class B < A
  def m0 = super() + [:b]
  def m1(a) = super(a + 1)
  def m3(a, b, c) = super(c, b, a)
  def m5(a, b, c, d, e) = super(e, d, c, b, a)
  def mb(a) = super(a) + [:b]
  def opt(a) = super(a, 9, 8, 7)
end
b = B.new
p b.m0, b.m1(1), b.m3(1, 2, 3), b.m5(1, 2, 3, 4, 5), b.mb(1) { :blk }, b.mb(2), b.opt(1)
class C < A
  define_method(:m1) { |a| super(a * 10) }
  define_method(:m5) { |*a| super(*a) }
end
p C.new.m1(3), C.new.m5(1, 2, 3, 4, 5)
def y0 = yield
def y1(a) = yield(a)
def y2(a) = yield(a, a)
def y4 = yield(1, 2, 3, 4)
p y0 { :z }, y1(5) { |x| x * 2 }, y2(3) { |x, y| x + y }, y4 { |*a| a }, y1([1, 2]) { |x, y| [x, y] }
def o0 = [1].map { yield }
def o1(a) = [1].map { yield a }
def o3(a) = [1].map { [2].map { yield a, a, a } }
p o0 { :oz }, o1(7) { |x| x }, o3(1) { |*a| a }
begin
  y0
rescue LocalJumpError => e
  p [e.class, e.message]
end
begin
  o1(1)
rescue LocalJumpError => e
  p [e.class, e.message]
end
def nested
  r = []
  3.times { |i| r << yield(i) }
  r
end
p nested { |i| i * i }
p (1..3).each_slice(2).map { |a| a }
