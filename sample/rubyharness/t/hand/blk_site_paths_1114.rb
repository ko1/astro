# A literal-block call past the entry hit (2026-11-14): the site reads its operands back from its node, and a
# block-taking C method the cache holds is called from there.  Every way out of the block and of the method, the
# receiver's class changing under one site, and the cache going stale.
class Y
  def one(x) = yield(x)
  def none = yield
  def maybe(f) = f ? yield : :no
  def given = block_given?
  def conv(&b) = b
  def each
    yield 10
    yield 20
  end
end
y = Y.new

# --- C methods through a receiver site
def each_sum(a) = (t = 0; a.each { |x| t += x }; t)
p each_sum([1, 2, 3]), each_sum([]), each_sum(1..4), each_sum(y), each_sum([5]), each_sum({ 1 => 2 }.keys)
def first_big(a) = a.each { |x| break x * 100 if x > 1 }
p first_big([1, 2, 3]), first_big([0]), first_big([])
def nexts(a) = a.map { |x| next 0 if x.odd?; x }
p nexts([1, 2, 3, 4])
def ret_in(a) = (a.each { |x| return [:ret, x] if x == 2 }; :none)
p ret_in([1, 2, 3]), ret_in([1])
def idx(a, v) = a.index { |x| x == v }
p idx([4, 5, 6], 5), idx([], 1), idx([4], 9)
def rev(a) = (r = []; a.reverse_each { |x| r << x }; r)
p rev([1, 2, 3]), rev([])
def fetch_d(h, k) = h.fetch(k) { |m| "no #{m}" }
p fetch_d({ a: 1 }, :a), fetch_d({ a: 1 }, :b), fetch_d([7, 8], 1), fetch_d([7, 8], 5)
def tm(n) = (t = 0; n.times { |i| t += i }; t)
p tm(4), tm(0), tm(10)
def redo_once(a) = (c = 0; a.each { |x| c += 1; redo if c == 1 }; c)
p redo_once([1, 2])
def self_in_block(a) = a.map { |x| [self.class, x] }
p self_in_block([1])
class Y
  def ivar_blk(a) = (@acc = 0; a.each { |x| @acc += x }; @acc)
end
p y.ivar_blk([1, 2, 3])

# --- the receiver's class changes under one site, then the method does
def poly(o) = (r = []; o.each { |x| r << x }; r)
5.times { p poly([1]), poly(1..2), poly(y), poly({ a: 1 }), poly("ab\ncd".each_line) }
sa = [1, 2]
def sa.each = yield(:singleton)
p poly(sa), poly([3])
class SubA < Array
  def each
    yield :sub
    super
  end
end
p poly(SubA.new([1])), poly([4]), poly(SubA.new([2]))
class Array
  alias __each_1114 each
  def each(&b)
    yield :reopened
    __each_1114(&b)
  end
end
p poly([1]), rev([1, 2])
class Array
  alias each __each_1114
  remove_method :__each_1114
end
p poly([1]), rev([1, 2])

# --- raises: from the block, from the C method, wrong arity
def raiser(a) = a.each { |x| raise ArgumentError, "bad #{x}" }
begin
  raiser([1])
rescue => e
  p e.message, e.backtrace_locations.first(3).map(&:label), e.backtrace_locations.first(3).map(&:lineno)
end
def c_raises(a) = a.fetch(9) { raise IndexError, "from block" }
p((c_raises([]) rescue [$!.class, $!.message]))
def arity(a) = a.each(1) { }
p((arity([1]) rescue $!.class))
def frozen_map(a) = a.map! { |x| x + 1 }
p((frozen_map([1].freeze) rescue $!.class))
p frozen_map([1])
def ens(a)
  a.each { |x| break x }
  :after
ensure
  $ens = :ran
end
p ens([1]), $ens
def throwing(a) = catch(:t) { a.each { |x| throw :t, x * 2 }; :none }
p throwing([3]), throwing([])

# --- implicit-self C methods with a literal block
def looped = (i = 0; loop { i += 1; break i * 2 if i > 2 })
p looped, looped
def tapped(o) = o.tap { |v| $tap = v }
p tapped(3), $tap
class Y
  def via_self = (r = []; each { |v| r << v }; r)
  def then_self = itself.then { |s| s.class }
  def tap_self = tap { |s| @tapped = s.class }
  def lam = lambda { |x| x + 1 }
  def prc = proc { |x| [x, self.class] }
  def ie = instance_eval { @iv = 7 }
  def catcher = catch { |tag| throw tag, :thrown }
  def frz = [3, 1, 2].sort_by { |x| -x }
end
p y.tap_self.class, y.via_self, y.then_self, y.lam.call(1), y.lam.lambda?, y.prc.call(2), y.ie, y.catcher, y.frz
3.times { p y.via_self }
def loop_ret = loop { return :returned }
p loop_ret
def loop_stop = (loop { raise StopIteration }; :stopped)
p loop_stop

# --- a Ruby method that yields, the block's ways out through the entry's cold tail
p y.one(1) { |v| break v * 100 }
p y.one(1) { |v| next v - 1 }
p y.none { :none }
def ret_from(y) = (y.one(1) { |v| return [:returned, v] }; :not_here)
p ret_from(y), ret_from(y)
def brk_loop(y) = (r = []; 4.times { |i| r << y.one(i) { |v| break :b if v == 2; v } }; r)
p brk_loop(y)
def raise_in(y) = y.one(1) { raise "boom" }
begin
  raise_in(y)
rescue => e
  p e.message, e.backtrace_locations.first(3).map(&:label)
end
p y.maybe(false) { 1 }
p y.maybe(true) { 1 }
p y.given { }
p y.given
b = y.conv { |x| x * 3 }
p b.call(2), b.lambda?, b.arity
bb = y.conv { break 1 }
p((bb.call rescue $!.class))
class Y
  def self_calls = [one(1) { |v| break v + 5 }, none { self.class }, (one(2) { |v| v })]
  def self_ret = (one(1) { |v| return :self_ret }; :no)
end
p y.self_calls, y.self_ret
def captured(y) = (a = 1; y.one(2) { |v| a += v }; fs = [1, 2].map { |i| -> { a + i } }; [a, fs.map(&:call)])
p captured(y)

# --- inside instance_eval / class_exec: the definee and the class variables stay the block's
class Y
  @@cv = :y_cv
  def yield_cv = [yield, @@cv]
end
class Holder
  @@cv = :holder_cv
  def run(y, o)
    r = []
    o.instance_eval { 2.times { r << y.yield_cv { def from_blk_1114 = :z; @@cv } } }
    Holder.class_exec { 2.times { r << y.yield_cv { @@cv } } }
    o.instance_eval { [1].each { def from_each_1114 = :e } }
    r
  end
end
o = Object.new
p Holder.new.run(y, o), o.singleton_methods.sort

# --- refinements at the site
module RefEach
  refine Array do
    def each
      yield :refined
    end
  end
end
using RefEach
def refined_site(a) = (r = []; a.each { |x| r << x }; r)
p refined_site([1, 2]), poly([1, 2])

# --- TracePoint turned on after the sites cached
ev = []
tp = TracePoint.new(:c_call) { |t| ev << t.method_id if t.method_id == :reverse_each }
tp.enable { rev([1]) }
p ev
p rev([1, 2])
