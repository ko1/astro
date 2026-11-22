# 16 本のスレッドが 1 つの TCPServer へ connect / accept する。koruby は TCPServer の backlog が 5 で、
# 7 本目の connect がカーネルの中で止まり、accept するスレッドも回らずにプロセスごと止まっていた。
# 直し: connect はいつも非ブロックで投げて blop で待つ、TCPServer / UNIXServer の backlog は CRuby と同じ SOMAXCONN
require "socket"
srv = TCPServer.new("127.0.0.1", 0); port = srv.addr[1]
n = 16
sv = n.times.map { Thread.new { srv.accept } }
cl = n.times.map { Thread.new { TCPSocket.new("127.0.0.1", port) } }
socks = cl.map(&:value) + sv.map(&:value)
p [socks.size, socks.all? { _1.is_a?(TCPSocket) }]
socks.each(&:close); srv.close
