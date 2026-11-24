# UNIXSocket#send_io は IO か Integer の fd だけ（nil は TypeError「neither IO nor file descriptor」）・recv_io の fd は close-on-exec・getsockopt の Option はソケットのファミリ（UNIX）で、TYPE は SOCK_STREAM、PEERCRED は pid / euid / egid（test_unix の test_fd_passing / test_getcred_ucred、11/24）
require "socket"
r1, w = IO.pipe
s1, s2 = UNIXSocket.pair
p((s1.send_io(nil) rescue [$!.class, $!.message]))
p((s1.send_io("x") rescue [$!.class, $!.message]))
s1.send_io(r1)
r2 = s2.recv_io
p r1.stat.ino == r2.stat.ino, r1.fileno != r2.fileno, r2.close_on_exec?
w.syswrite "a"
p r2.sysread(10)
s1.send_io(w.fileno)
w3 = s2.recv_io(nil)
p w3.is_a?(Integer)
o = s1.getsockopt(:SOCKET, :PEERCRED)
p o.family, o.inspect.sub(/pid=\d+/, "pid=X").sub(/euid=\d+/, "euid=Y").sub(/egid=\d+/, "egid=Z")
p s1.getsockopt(:SOCKET, :TYPE).inspect
t = TCPServer.new("127.0.0.1", 0)
p t.getsockopt(:SOCKET, :REUSEADDR).inspect, t.getsockopt(:SOCKET, :TYPE).inspect, t.getsockopt(:SOCKET, :TYPE).family
u = UDPSocket.new
p u.getsockopt(:SOCKET, :TYPE).inspect
[s1, s2, r1, r2, w, t, u].each(&:close)
