# Kernel#set_trace_func / Thread#set_trace_func / Thread#add_trace_func over TracePoint: CRuby's events (line,
# class, end, call, return, c-call, c-return, raise; no b-call), "c-call" names, proc(event, file, line, id, binding,
# klass); its own c-return first, the replacing call's c-call last; nothing from the plumbing itself.
events = []
set_trace_func(proc { |event, file, lineno, mid, binding, klass| events << [event, lineno, mid, klass] if file == __FILE__ })
def add(x, y)
  x.send(:+, y)
end
x = add(1, 1)
[3].max
set_trace_func(nil)
events.each { p _1 }
p set_trace_func(nil)
def m1b = [3].max
ev = []
t = Thread.new {
  Thread.current.add_trace_func proc { |e, f, l, id, b, k| ev << [e, l, id] if f == __FILE__ }
  m1b
  x = 1
}
t.join
m1b
ev.each { p _1 }
th = Thread.new { Thread.current.set_trace_func(proc { |*a| ev << a[0] }); Thread.current.set_trace_func(nil) }
th.join
p ev.last(2)
p((set_trace_func(1) rescue $!.class)), set_trace_func(nil)
