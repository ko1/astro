# spawn は子に渡す fd の O_NONBLOCK を外す（親と同じ開いたファイル）。koruby は「非ブロックにした」という記録を信じて、
# その後の read_nonblock が O_NONBLOCK を付け直さずに read してプロセスごと止まり、ふつうの読み出しも他のスレッドを止めうる形だった
require "fcntl"
r, w = IO.pipe
fl = ->(io) { (io.fcntl(Fcntl::F_GETFL) & File::NONBLOCK) != 0 }
pid = spawn("true", in: r); Process.wait(pid)
p [fl.(r), fl.(w)]
begin; r.read_nonblock(1); rescue IO::WaitReadable; end
p [fl.(r), fl.(w)]
begin; w.write_nonblock("y"); rescue IO::WaitWritable; end
p [fl.(r), fl.(w)]
pid = spawn("true", out: w, in: r); Process.wait(pid)
p [fl.(r), fl.(w)]
r.read_nonblock(1); w.write_nonblock("z")
p [fl.(r), fl.(w)]
r, w = IO.pipe
pid = spawn("true", in: r); Process.wait(pid)
th = Thread.new { r.read(2) }      # 待つ間も主スレッドは走る
Thread.pass
w.write("ok")
p th.value
