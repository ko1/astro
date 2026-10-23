# TracePoint :c_call / :c_return: around C methods (send, receiverless call, block call, super) and attr_reader /
# attr_writer, with the caller's position, the method and class, return_value; a method CRuby writes in Ruby
# (Array#first, Integer#times, Kernel#class) gives :call / :return instead.  enable { } runs its block by yield (no
# Proc#call event) and its bookkeeping (Array#include? on the active list) gives none.  The hook's caller is the
# calling frame.  power_assert's load check (enable { __id__ } sees a c_return) passes.
ev = []
tp = TracePoint.new(:c_call, :c_return) { |t| ev << [t.event, t.method_id, t.defined_class, t.lineno, (t.event == :c_return ? t.return_value : nil)] }
a = [3, 1, 2]
tp.enable do
  a.max
  a.sort.first
  "abc".upcase
  a.each { |x| x }
end
ev.each { p _1 }
captured = false
TracePoint.new(:return, :c_return) { |t| captured = true if t.return_value && t.callee_id }.enable { __id__ }
p captured
tp2 = TracePoint.new(:c_call) { |t| p [t.event, t.method_id, t.path == __FILE__, t.lineno] }
tp2.enable { [1].max }
p [1, 2].max
def start
  yield
end
def t
  start do
    tp = TracePoint.new(:c_call, :call, :c_return) { |x| p [x.event, x.method_id, caller_locations.map { "#{_1.lineno}:#{_1.label}" }.first(6)]; tp.disable if x.event == :c_return }
    tp.enable
    [1].max
  end
end
t
def u = start { [caller_locations(0).map { "#{_1.lineno}:#{_1.label}" }.first(4)] }
p u
class Pt; attr_accessor :x; def initialize = (@x = 1); end
pt = Pt.new
ev2 = []
tp3 = TracePoint.new(:c_call, :c_return, :call, :return) { |t| ev2 << [t.event, t.method_id] }
tp3.enable { pt.x = 5; pt.x; [3, 1].first; 1.class; [1].each { } }
p ev2
o = Object.new
ev3 = []
TracePoint.new(:c_return) { |t| ev3 << [t.method_id, t.return_value.class] }.enable { __id__; self.__id__; o.__id__; hash; [1].each { } }
p ev3
tq = TracePoint.new(:c_return) { |t| p [t.method_id, t.defined_class, caller_locations(1, 3).map(&:label)] }
tq.enable; t2 = TracePoint.new(:call) {}; t2.enable { 1 }; tq.disable
class Pt2; attr_accessor :x; def initialize = (@x = 1); def go = [x, (self.x = 3), hash.class, frozen?]; end
pt = Pt2.new
ev = []
TracePoint.new(:c_call, :c_return) { |t| ev << [t.event, t.method_id] }.enable { pt.go }
p ev
class Q3
  attr_reader :v
  def go
    a = hash
    b = v
    c = frozen?
    [a.class, b, c]
  end
  def kw(k: 1) = k
  def go2 = kw(k: hash.class)
end
q = Q3.new
ev = []
TracePoint.new(:c_call) { |t| ev << [t.method_id, t.lineno] }.enable { q.go; q.go2 }
p ev
