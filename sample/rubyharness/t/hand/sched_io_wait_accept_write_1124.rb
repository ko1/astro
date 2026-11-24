# non-blocking fiber で accept / write が待つときは scheduler.io_wait を通る（rb_io_maybe_wait）。io_wait が false なら IO::TimeoutError、nil なら Errno::EAGAIN（accept(2)）。blocking な fiber では呼ばない（rubyspec の tcpserver / unixserver accept・io/write の Fiber scheduler 節、11/24）
Warning[:experimental] = false   # CRuby: IO::Buffer under a scheduler
require "socket"
require "io/nonblock"

class LogSched
  attr_reader :events
  def initialize = @events = []
  def block(*a) = (@events << [:block]; Fiber.yield)
  def unblock(*a) = nil
  def kernel_sleep(*a) = (@events << [:kernel_sleep]; Fiber.yield)
  def io_wait(io, ev, tmo) = (@events << [:io_wait, io.fileno, ev, tmo]; Fiber.yield)
  def fiber_interrupt(*a) = nil
  def fiber(*a, &b) = Fiber.new(blocking: false, &b).tap(&:resume)
end

def with_sched
  s = LogSched.new
  Fiber.set_scheduler(s)
  yield s
ensure
  Fiber.set_scheduler(nil)
end

srv = TCPServer.new("127.0.0.1", 0)
port = srv.connect_address.ip_port
with_sched do |s|
  f = Fiber.new(blocking: false) { srv.accept }
  f.resume
  p s.events == [[:io_wait, srv.fileno, IO::READABLE, nil]]
  cl = TCPSocket.new("127.0.0.1", port)
  IO.select([srv])
  sock = f.resume(IO::READABLE)
  p sock.class
  cl.write("hi"); p sock.read(2)
  sock.close; cl.close
end
with_sched do
  f = Fiber.new(blocking: false) { srv.accept }
  f.resume
  p((f.resume(false) rescue [$!.class, $!.message]))
end
with_sched do
  f = Fiber.new(blocking: false) { srv.sysaccept }
  f.resume
  p((f.resume(nil) rescue [$!.class, $!.message]))
end
srv.close

path = "/tmp/koruby_sched_unix_#{$$}.sock"
us = UNIXServer.new(path)
with_sched do |s|
  f = Fiber.new(blocking: false) { us.accept }
  f.resume
  p s.events.map(&:first)
  c = UNIXSocket.new(path)
  IO.select([us])
  a = f.resume(IO::READABLE)
  p a.class
  a.close; c.close
end
us.close
File.unlink(path)

r, w = IO.pipe
w.nonblock = true
nil until w.write_nonblock("x" * 65536, exception: false) == :wait_writable
with_sched do |s|
  ws = 2.times.map { Fiber.new(blocking: false) { w.write("y") }.tap(&:resume) }
  # the second writer waits on the IO (koruby) or on the first writer's lock (CRuby: block); the spec allows both
  p s.events.count { |e| e[0] == :io_wait || e[0] == :block }, s.events.first[0..1] == [:io_wait, w.fileno]
  nil until r.read_nonblock(65536, exception: false) == :wait_readable
  ws.each { |f| f.resume(IO::WRITABLE) while f.alive? }
  p r.read_nonblock(2)
end
r.close; w.close
