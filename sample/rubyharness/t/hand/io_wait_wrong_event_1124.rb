# IO#wait / #wait_readable / #wait_writable: 頼んだのと違う向きで準備ができた（書き手の閉じたパイプの読み側の POLLHUP）なら false（io_wait_event）、向きの違う IO の wait_readable / wait_writable は IOError（11/24）
require "io/wait"
def t = yield rescue [$!.class, $!.message]
r, w = IO.pipe
p t { r.wait(:write, 0) }, t { r.wait_writable(0) }, t { r.wait(IO::WRITABLE, 0) }, t { r.wait(0, :write) }
w.close
p t { r.wait(:write, 0) }, t { r.wait_writable(0) }, t { r.wait(IO::WRITABLE, 0) }, t { r.wait(0, :write) }
p t { r.wait(:read, 0).equal?(r) }, t { r.wait(IO::READABLE, 0) }
r2, w2 = IO.pipe
p t { w2.wait(:read, 0) }, t { w2.wait_readable(0) }, t { w2.wait(IO::READABLE, 0) }, t { w2.wait(:write, 0).equal?(w2) }, t { w2.wait(IO::WRITABLE, 0) }
