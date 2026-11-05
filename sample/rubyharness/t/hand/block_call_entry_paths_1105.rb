# A block call into a method that yields, through the method's block entry and the yield's inlined binding
# (2026-11-05): every way out of the block and of the method, each shape the fast paths must hand on.
class Y
  def one(x) = yield(x)
  def two(a, b) = yield(a, b)
  def none = yield
  def twice(x) = [yield(x), yield(x + 1)]
  def rescuing(x)
    yield(x)
  rescue ArgumentError => e
    [:rescued, e.message]
  end
  def depth(n, &b) = n == 0 ? yield(0) : depth(n - 1) { |v| b.call(v + 1) }
end
y = Y.new
p y.one(1) { |v| v + 1 }
p y.two(1, 2) { |a, b| a * 10 + b }
p y.none { :none }
p y.twice(3) { |v| v * v }
p y.one(1) { |v| break v * 100 }
p y.one(1) { |v| next v - 1 }
r = 0; p y.one(1) { |v| r += 1; redo if r < 3; r }
p y.one([1, 2]) { |a, b| [a, b] }
p y.one(5) { |a, b| [a, b] }
p y.two(1, 2) { |a| a }
p y.two(1, 2) { |a, b, c| [a, b, c] }
p y.none { |a| a }
lam = ->(v) { v * 2 }
p y.one(4, &lam)
p((y.two(1, 2, &->(a) { a }) rescue $!.class))
p y.rescuing(1) { |v| raise ArgumentError, "bad #{v}" }
def ret_from_block(y) = (y.one(1) { |v| return [:returned, v] }; :not_here)
p ret_from_block(y)
procs = 3.times.map { |i| y.one(i) { |v| -> { v + i } } }
p procs.map(&:call)
p y.depth(50) { |v| v }
begin
  y.one(1) { |v| raise "boom" }
rescue => e
  p e.message, e.backtrace_locations.first(3).map(&:label)
end
p((y.one(1) rescue $!.class))
def deep(n, y) = n == 0 ? 0 : y.one(n) { |v| v + deep(n - 1, y) }
p deep(200, y)
class Z
  def run(n) = (0...n).sum { |i| helper(i) { |v| v * 2 } } + priv(1) { |v| v + 1 } + (helper(2) { |v| break 100 })
  def helper(x) = yield(x) + 1
  private def priv(x) = yield(x)
  def via_self = self.helper(3) { |v| v }
end
p Z.new.run(10), Z.new.via_self
p((Z.new.priv(1) { } rescue $!.class))
class Y
  def one(x) = [:redefined, yield(x)]
end
p y.one(1) { |v| v }
