# TCPSocket.new: open_timeout と connect_timeout / resolv_timeout の併用は ArgumentError、host も port も nil は ResolutionError（test_tcp、11/23）
require "socket"
begin; TCPSocket.new("localhost", 12345, open_timeout: 0.01, resolv_timeout: 0.01); rescue => e; p e; end
begin; TCPSocket.new("localhost", 12345, open_timeout: 0.01, connect_timeout: 0.01); rescue => e; p e; end
begin; TCPSocket.open(nil, nil); rescue => e; p e.class; end
s = TCPServer.new("127.0.0.1", 0)
c = TCPSocket.new(nil, s.addr[1]); p c.class; c.close; s.close
