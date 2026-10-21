# Ractor.select(..., timeout:) returns nil when nothing is ready in time.
Warning[:experimental] = false
p1, p2 = Ractor::Port.new, Ractor::Port.new
t = Process.clock_gettime(Process::CLOCK_MONOTONIC)
p Ractor.select(p1, p2, timeout: 0.1)
p (Process.clock_gettime(Process::CLOCK_MONOTONIC) - t).between?(0.09, 1.0)
p2 << :b
p Ractor.select(p1, p2, timeout: 10) == [p2, :b]
p Ractor.select(Ractor.new { 7 }) .last
Fiber[:key] = "creator"
p Ractor.new { Fiber[:key] }.value
p Ractor.new { Fiber[:x] = 1; Fiber[:x] }.value, Fiber[:key]
p Thread.new { Fiber[:key] }.value
m = Thread.current.group.object_id
p Ractor.new { Thread.current.group.object_id }.value != m
p Ractor.new { g = Thread.current.group; [Thread.new { Thread.current.group.equal?(g) }.value, g.list.size] }.value
