# read_nonblock leaves the buffer alone while it would block (CRuby), and empties it at EOF
require "socket"
r, w = IO.pipe
b = +"garbage"; p [r.read_nonblock(10, b, exception: false), b]
w << "ab"; b = +"garbage"; p [r.read_nonblock(10, b, exception: false), b]
w.close; b = +"garbage"; p [r.read_nonblock(10, b, exception: false), b]
s = TCPServer.new("127.0.0.1", 0); c = TCPSocket.new("127.0.0.1", s.connect_address.ip_port); a = s.accept
b = +"garbage"; p [a.read_nonblock(10, b, exception: false), b]
b = +"garbage"; begin; a.read_nonblock(10, b); rescue IO::WaitReadable; p [:wr, b]; end
