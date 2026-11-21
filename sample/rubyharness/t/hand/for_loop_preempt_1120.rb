# A thread spinning in a `for` loop lets the others run (and can be killed / raised into)
flag = false
t = Thread.new { sleep 0.05; flag = true }
n = 0
for i in 1..50_000_000
  n += 1
  break if flag
end
p flag, n < 50_000_000
flag2 = false
t2 = Thread.new { sleep 0.05; flag2 = true }
ary = Array.new(1000) { _1 }
m = 0
for x in ary * 50_000
  m += 1
  break if flag2
end
p flag2
spin = Thread.new { for _ in 1..1_000_000_000; end; :done }
spin.report_on_exception = false   # the backtrace's top line differs (todo: Thread#raise into a loop has line 0)
sleep 0.05
spin.raise(RuntimeError, "stop")
p((spin.value rescue $!.message))
k = Thread.new { for _ in [1] * 100_000_000; end }
sleep 0.05; k.kill; p k.join(5).nil? ? :hung : k.status
r = 0; for a, b in [[1, 2], [3, 4]]; r += a * b; end; p r
for q in (1..3); redo if (q == 2 && (r += 1) < 16); end; p r
