# A comparison error names an operand's class with the class's own #to_s (CRuby's "%"PRIsVALUE; EnvUtil.labeled_class).
# `break` in a fork block: the child reports "unexpected break" and exits 1 (CRuby's rb_protect(rb_yield) + ruby_stop).
e = Class.new { singleton_class.class_eval { define_method(:to_s) { "E\u{30a8 30e9 30fc}" } } }
p((1.0 < e.new rescue $!.message))
p((e.new.instance_eval { 1 } < e.new rescue $!.message))
p((1 < Object.new rescue $!.message.sub(/0x\h+/, "")), ("a" < 1 rescue $!.message), ([3, nil].max rescue $!.message))
r, w = IO.pipe
pid = fork do
  r.close
  $stderr.reopen(w)
  at_exit { $!.class }
  break
end
w.close
err = r.read
_, st = Process.wait2(pid)
p st.success?, st.signaled?, err.sub(/\A.*?:\d+:/, "FILE:")
# Array#max / #min call `best <=> e` (minmax: max first), and name the operands as CRuby does
class V; attr_reader :v; def initialize(v) = @v = v; def <=>(o) = (print "[#{v},#{o.v}]"; v <=> o.v); include Comparable; end
p [3, 1, 4, 1, 5].map { V.new(_1) }.max.v, [3, 1, 4, 1, 5].map { V.new(_1) }.min.v, [3, 1, 4, 1, 5].map { V.new(_1) }.minmax.map(&:v)
[[3, nil], [3, :a], [3, true], [3, "a"], [3, [1]], ["a", 3], ["a", nil], [1.5, nil], [1.5, "a"], [nil, 3], [[1], 3], [:a, 3]].each do |a|
  p [(a.max rescue $!.message), (a.min rescue $!.message)]
end
