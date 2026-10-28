# a method CRuby writes in C that koruby's prelude writes in Ruby (Enumerator#next) gives :c_call / :c_return
# (power_assert's nil_path_location_test reads the first event's position)
obj = []
def obj.foo; self; end
enum = Enumerator.new { |y| y << obj.foo }
ev = []
tp = TracePoint.new(:call, :return, :c_call, :c_return) { |t| ev << [t.event, t.method_id, t.lineno] if t.path == __FILE__ }
tp.enable { enum.next.foo }
p ev.select { %i[next foo].include?(_1[1]) }
ev = []
tp = TracePoint.new(:c_call) { |t| ev << t.method_id if t.method_id == :next }
e2 = [1, 2].each
tp.enable { e2.next; e2.next }
p ev
