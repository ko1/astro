# TracePoint: a hook's caller is the traced frame (the hook was sent from C without a link, so a :line / :call hook's
# caller stopped at itself, and a :raise one ran inside Kernel#raise and an Array#reverse_each); :raise reports the
# `raise` call's line and :rescue the clause's line (both were 0).  The tracer gem prints depth and position from these.
def foo
  x = 1
  x
end
tp = TracePoint.new(:line, :call, :return) { |t| puts "#{t.event} #{t.lineno}: " + caller(0).map { _1[/:in (.*)/, 1] }.join(" < ") if t.path == __FILE__ }
tp.enable
foo
tp.disable
base = caller.size
tp = TracePoint.new(:raise, :rescue) { |t| p [t.event, t.lineno, t.raised_exception.message, caller.size - base, caller_locations(1, 1)[0].lineno] }
tp.enable
begin
  raise "boom"
rescue
end
begin
  raise ArgumentError, "a"
rescue TypeError
rescue ArgumentError => e
end
def m
  yield
rescue => e
  :r
end
m { raise "inner" }
(raise "mod") rescue nil
tp.disable
