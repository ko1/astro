# 始まる前に kill したスレッドが run queue に残ったまま Thread.pass すると、pop は自分自身を返す。
# fctx の切り替え（11/22〜）は自分へは切り替えられず SEGV していた（test_proc を通しで流すと終わりに落ちた）
t = Thread.new { 1 }
t.kill
Thread.pass
p :a, t.status, t.alive?
t2 = Thread.new { 2 }
t2.kill
t2.join
Thread.pass
p :b, t2.value
ts = 3.times.map { |i| Thread.new { i } }
ts.each(&:kill)
5.times { Thread.pass }
p :c, ts.map(&:status)
q = Queue.new
w = Thread.new { q.pop }
k = Thread.new { 9 }
k.kill
Thread.pass
q << 7
p :d, w.value
x = 0
t3 = Thread.new { 1 }
t3.kill
200_000.times { x += 1 }   # the timer's slice end: korb_thread_check_ints pushes cur and yields
p :e, x
