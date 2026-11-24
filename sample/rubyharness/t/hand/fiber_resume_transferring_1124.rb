# transfer で離れた fiber を resume すると FiberError「attempt to resume a transferring fiber」（fiber_resume_kw。11/24）
f1 = Fiber.new { Fiber.yield; :x }
f2 = Fiber.new { f1.transfer; :y }
main = Fiber.current
f3 = Fiber.new { main.transfer; :z }
f3.transfer
p((f3.resume rescue [$!.class, $!.message]))
