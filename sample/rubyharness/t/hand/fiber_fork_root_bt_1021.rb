# A fork in a non-root fiber makes that fiber the child's root: when it ends, the child process ends (at_exit runs,
# an escaped exception is reported and exits 1). An exception out of a fiber keeps only the fiber's frames.
$stderr = $stdout
r, w = IO.pipe
pid = Fiber.new { x = fork; if x.nil? then at_exit { w.puts "child at_exit" }; w.puts "child #{Fiber.current.alive?}"; end; x }.resume
_, st = Process.waitpid2(pid)
pid2 = Fiber.new { x = fork; if x.nil? then w.puts "exit 3"; w.flush; exit 3; end; x }.resume
_, st2 = Process.waitpid2(pid2)
w.close
puts r.read, st.exitstatus, st2.exitstatus
puts "parent continues"

begin; Fiber.new { raise "x" }.resume; rescue => e; p e.backtrace; end
def m = Fiber.new { raise "y" }.resume
begin; m; rescue => e; p e.backtrace; end
def deep = raise("z")
begin; Fiber.new { [1].each { deep } }.resume; rescue => e; p e.backtrace, e.backtrace_locations.map(&:lineno); end
f = Fiber.new { Fiber.yield; raise "q" }
f.resume
begin; f.resume; rescue => e; p e.backtrace; end

# nested: a fork inside a transferred fiber of a fork's child; the grandchild's root is that fiber
pid = nil
Fiber.new do
  pid = fork do
    xpid = nil
    Fiber.new {
      xpid = fork do
        100.times { Fiber.new {}.transfer; Fiber.new { Fiber.yield } }
        exit!(true)
      end
    }.transfer
    _, status = Process.waitpid2(xpid)
    exit!(status.success?)
  end
end.resume
_, status = Process.waitpid2(pid)
p status.success?
