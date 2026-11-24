# &block で受けた Proc を利用者の演算子メソッド（<< + - ==）の中で call して break すると LocalJumpError だった: 演算子の送り（korb_op_send_ic / entry_ic、node_eq の OPEQIC）が link のセルを node の cursor の 1 つ上に置くのに、距離は cursor から測っていた（net/http の read_body { break }、11/24）
class Adapter
  def initialize(block) = @block = block
  def <<(s) = @block.call(s)
end
def read_body(&block)
  a = Adapter.new(block)
  %w[x y z].each { |c| a << c }
  :finished
end
r = read_body { |s| break [:broke, s] }
p r
def wrap(&b) = read_body(&b)
p wrap { |s| break [:w, s] }
def inner(dest) = %w[1 2].each { |c| dest << c }
def rb2(&block)
  inner(Adapter.new(block))
  :finished2
end
p rb2 { |s| break [:rb2, s] }
def rb3(&block)
  ad = Adapter.new(block)
  yield_through(ad)
end
def yield_through(ad) = [1].each { ad << "q" }
p rb3 { |s| break [:rb3, s] }
class Adapter4
  def initialize(block) = @block = block
  def <<(s) = @block.call(s)
  def +(s) = @block.call(s)
  def -(s) = @block.call(s)
  def ==(s) = @block.call(s)
  def [](s) = @block.call(s)
  def call_bt(s) = (@block.call(caller_locations(0, 3).map(&:label)))
end
def v_shl(&b) = (Adapter4.new(b) << 1; :fin)
def v_plus(&b) = (Adapter4.new(b) + 1; :fin)
def v_minus(&b) = (Adapter4.new(b) - 1; :fin)
def v_eq(&b) = (Adapter4.new(b) == 1; :fin)
def v_aref(&b) = (Adapter4.new(b)[1]; :fin)
%i[v_shl v_plus v_minus v_eq v_aref].each do |m|
  r = begin; send(m) { |s| break [m, s] }; rescue LocalJumpError => e; [m, e.message]; end
  p r
end
x = Adapter4.new(proc { |s| s })
def x.<<(s) = caller_locations(1, 2).map(&:label)
p x << 1
class V
  def initialize(x) = @x = x
  def +(o) = (caller(0, 3).map { _1.sub(/^.*\//, "") })
  def ==(o) = (caller(0, 3).map { _1.sub(/^.*\//, "") })
  def <<(o) = raise("boom")
  def -(o) = binding.local_variable_get(:o)
end
def f(v) = v + 1
def g(v) = v == 2
p f(V.new(1)), g(V.new(1))
begin; V.new(1) << 3; rescue => e; p e.backtrace.first(2).map { _1.sub(/^.*\//, "") }; end
p V.new(1) - 9
def h = yield
p h { V.new(1) + 2 }
x = [V.new(1)].map { |v| v + 5 }
p x
