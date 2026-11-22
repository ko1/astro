# RUBY_SHARED_FIBER_POOL_MAXIMUM_COUNT (test_fiber's test_fiber_pool_stack_acquire_failure*): at the maximum, Fiber.new
# collects first (even under GC.disable) and raises FiberError only when no stack came back
require "rbconfig"
env = { "RUBY_SHARED_FIBER_POOL_MAXIMUM_COUNT" => "128" }
a = IO.popen([env, RbConfig.ruby, "-e", <<~'RUBY'], &:read)
  GC.disable
  before = GC.count
  256.times { Fiber.new { Fiber.yield }.resume }
  p GC.count > before
RUBY
p a
b = IO.popen([env, RbConfig.ruby, "-e", <<~'RUBY'], &:read)
  GC.disable
  fibers = []
  begin
    loop do
      Fiber.new { fibers << Fiber.current; Fiber.yield }.resume
      raise "expected FiberError before this" if fibers.size > 128
    end
  rescue FiberError
    p [:fiber_error, fibers.size <= 128]
  end
RUBY
p b
p IO.popen([RbConfig.ruby, "-e", "p 300.times.map { Fiber.new { Fiber.yield }.tap(&:resume) }.size"], &:read)
