def r(n); r(n + 1); rescue SystemStackError; n; end
5.times { |i| p [:rescue_deepest, i, r(0) > 1000] }
def t(n); t(n + 1); rescue SystemStackError; throw :out, n; end
3.times { |i| p [:throw, i, catch(:out) { t(0) } > 1000] }
def b(n) = [1].each { b(n + 1) }
3.times { |i| p [:outer_rescue, i, (begin; b(0); rescue SystemStackError; :ok; end)] }
def d(n); d(n + 1); rescue SystemStackError => e; e.class; end
p [:deepest_class, d(0)]
th = Thread.new { 2.times.map { r(0) > 1000 } }
p [:thread, th.value]
p [:again, r(0) > 1000]
f = Fiber.new { a = r(0) > 1000; Fiber.yield a; r(0) > 1000 }
p [:fiber_first, f.resume]
p [:main_while_suspended, r(0) > 1000]
p [:fiber_again, f.resume]
p [:last, r(0) > 1000]
