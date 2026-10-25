# Socket.accept_loop leaves the accepted socket open: closing it is the block's job (net-smtp's FakeServer breaks out with it)
require 'socket'
srv = Socket.tcp_server_sockets('localhost', 0)
port = srv[0].local_address.ip_port
t = Thread.new { s = Socket.accept_loop(srv) { |c, _| break c }; p s.class, s.closed?; s.puts "hi"; s.close }
c = TCPSocket.new('localhost', port)
p c.gets
t.join
p((Socket.accept_loop([]) rescue [$!.class, $!.message]))
srv.each(&:close); c.close
