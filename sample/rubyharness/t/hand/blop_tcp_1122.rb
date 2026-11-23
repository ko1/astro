# blop と socket: TCP の echo（クライアントとサーバのスレッドが同じプロセス）、UNIX socket の往復
require "socket"
def t(tag) = (puts "#{tag}: #{(yield).inspect}" rescue puts("#{tag}: #{$!.class}: #{$!.message[0, 60]}"))
t(:tcp_echo) do
  srv = TCPServer.new("127.0.0.1", 0); port = srv.addr[1]
  st = 4.times.map { Thread.new { s = srv.accept; while (l = s.gets); s.write(l.upcase); end; s.close; :ok } }
  cl = 4.times.map { |k| Thread.new { s = TCPSocket.new("127.0.0.1", port); out = 20.times.map { |i| s.write("c#{k}-#{i}\n"); s.gets }; s.close; out.last } }
  r = cl.map(&:value).sort
  st.each(&:join); srv.close
  r
end
t(:unix_pair) do
  a, b = UNIXSocket.pair
  th = Thread.new { 100.times.map { b.read(2) }.uniq }
  100.times { a.write("u!") }
  th.value
end
t(:socket_read_timeout) do
  a, _b = UNIXSocket.pair
  a.timeout = 0.02
  begin; a.read(1); rescue IO::TimeoutError => e; e.class; end
end
