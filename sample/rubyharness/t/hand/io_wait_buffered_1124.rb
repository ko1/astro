# io/wait: 読み込みバッファに残りがあれば wait / wait_readable は待たずに true、wait(IO::READABLE, t) は READABLE（rb_io_read_pending、test_io_wait の *_buffered / test_wait_mask_readable、11/24）
require "io/wait"
r, w = IO.pipe
w.syswrite("foo\nbar\n")
r.gets
p r.wait(0.1), r.wait_readable(0.1), r.wait(IO::READABLE, 0.1)
r.read_nonblock(4)
p r.wait(0.01), r.wait_readable(0.01)
r2, w2 = IO.pipe; w2.write("a\nb\n"); w2.close; r2.gets; p r2.wait(IO::READABLE | IO::WRITABLE, 0), r2.wait(:read, 0)
