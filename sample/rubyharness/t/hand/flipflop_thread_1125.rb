# flip-flop の状態は、スレッド / fiber を起こした block と同じメソッドの env の分だけスレッドごと（CRuby の root_lep / root_svar、11/25）
def t(name)
  r = yield
  p [name, r]
rescue Exception => e
  p [name, e.class, e.message[0, 80]]
end

# 1: test_flip の test_shared_thread と同じ形（同じメソッドで起こしたスレッド）
def shared_thread
  ff = proc { |n| true if n==3..n==5 }
  v = 1..9
  a = true
  th = Thread.new { v.select { |i| Thread.pass while a; ff[i].tap { a = true } } }
  v1 = v.select { |i| Thread.pass until a; ff[i].tap { a = false } }
  [v1, th.value]
end
t(:shared_thread) { shared_thread }
t(:shared_thread_again) { shared_thread }

# 2: 別のメソッドで作った proc を 2 つのスレッドが使う → 共有のまま（そのメソッドの env はどのスレッドの root でもない）
def make_ff = proc { |n| true if n==3..n==5 }
def other_method_proc
  ff = make_ff
  v = 1..9
  a = true
  th = Thread.new { v.select { |i| Thread.pass while a; ff[i].tap { a = true } } }
  v1 = v.select { |i| Thread.pass until a; ff[i].tap { a = false } }
  [v1, th.value]
end
t(:other_method_proc) { other_method_proc }

# 3: スレッドの中に書いた flip-flop（スレッドごとの状態。ループを跨いで持続する）
def inside_thread
  v = 1..8
  th = Thread.new { v.select { |i| true if i==2..i==4 } }
  [v.select { |i| true if i==2..i==4 }, th.value]
end
t(:inside_thread) { inside_thread }
def two_threads_each
  ths = 2.times.map { Thread.new { (1..6).select { |i| true if i==2..i==3 } } }
  ths.map(&:value)
end
t(:two_threads_each) { two_threads_each }

# 4: スレッドを起こしたメソッドの外から作った proc（トップレベル）。メインは env の状態、スレッドは別
$tff = proc { |n| true if n==3..n==5 }
def top_proc_threads
  a = true
  th = Thread.new { (1..9).select { |i| Thread.pass while a; $tff[i].tap { a = true } } }
  v1 = (1..9).select { |i| Thread.pass until a; $tff[i].tap { a = false } }
  [v1, th.value]
end
t(:top_proc_threads) { top_proc_threads }

# 5: 状態を持ったままスレッドを切り替える（main が ON のまま、スレッドが走る）
def interleave
  ff = proc { |n| true if n==2..n==4 }
  r = []
  r << ff[2]
  th = Thread.new { [ff[2], ff[3], ff[4], ff[3]] }
  r << th.value
  r << ff[3] << ff[4] << ff[3]
  r
end
t(:interleave) { interleave }

# 6: Fiber（fiber ごと。起こした block と同じメソッドの proc）
def fiber_same_method
  ff = proc { |n| true if n==2..n==4 }
  r = [ff[2]]
  f = Fiber.new { [ff[2], ff[3], ff[4], ff[3]] }
  r << f.resume
  r << ff[3] << ff[4] << ff[3]
  r
end
t(:fiber_same_method) { fiber_same_method }
def fiber_other_method
  ff = make_ff
  r = [ff[3]]
  f = Fiber.new { [ff[4], ff[5], ff[4]] }
  r << f.resume
  r << ff[4]
  r
end
t(:fiber_other_method) { fiber_other_method }
def fiber_inside
  f = Fiber.new { (1..6).select { |i| true if i==2..i==4 } }
  [f.resume, (1..6).select { |i| true if i==2..i==4 }]
end
t(:fiber_inside) { fiber_inside }
def fiber_yield_mid
  f = Fiber.new do
    a = (1..3).map { |i| i==2..i==4 ? :on : :off }
    Fiber.yield a
    (4..6).map { |i| i==2..i==4 ? :on : :off }
  end
  [f.resume, f.resume]
end
t(:fiber_yield_mid) { fiber_yield_mid }

# 7: スレッドの中のファイバ・ファイバの中のスレッド
def thread_fiber
  ff = proc { |n| true if n==2..n==4 }
  th = Thread.new { f = Fiber.new { [ff[2], ff[3]] }; [f.resume, ff[4], ff[3]] }
  [ff[2], th.value, ff[3]]
end
t(:thread_fiber) { thread_fiber }

# 8: スレッドが終わった後でも main の状態は残る
def after_threads
  ff = proc { |n| true if n==2..n==4 }
  ff[2]
  3.times { Thread.new { ff[3] }.join }
  [ff[3], ff[4], ff[3]]
end
t(:after_threads) { after_threads }

# 9: 多数のスレッド・GC を挟む
def many_threads
  ff = proc { |n| true if n==2..n==3 }
  ths = 6.times.map { Thread.new { GC.start; [ff[2], ff[3], ff[2]] } }
  ths.map(&:value) + [ff[2]]
end
t(:many_threads) { many_threads }
