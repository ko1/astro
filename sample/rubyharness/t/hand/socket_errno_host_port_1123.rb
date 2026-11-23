# socket の errno の文言は CRuby の "<strerror> - bind(2) for \"host\" port N"、ホストの #to_str で閉じたら IOError（test_udp、11/23）
require "socket"
in_use = UDPSocket.new; in_use.bind("127.0.0.1", 0); port = in_use.addr[1]
s = UDPSocket.new
begin; s.bind("127.0.0.1", port); rescue Errno::EADDRINUSE => e; p e.class, e.message.sub(port.to_s, "N"); end
u = UDPSocket.new
begin; u.send("\0" * 100_000, 0, "127.0.0.1", 7); rescue Errno::EMSGSIZE => e; p e.message; end
w = UDPSocket.new; w.connect("127.0.0.1", 9)
begin; w.send("x" * 100_000, 0); rescue Errno::EMSGSIZE => e; p e.message; end
x = UDPSocket.new; h = Object.new; h.define_singleton_method(:to_str) { x.close; "127.0.0.1" }
p((x.bind(h, 2000) rescue $!.class))
y = UDPSocket.new; h2 = Object.new; h2.define_singleton_method(:to_str) { y.close; "127.0.0.1" }
p((y.connect(h2, 1) rescue $!.class))
[in_use, s, u, w].each(&:close)
