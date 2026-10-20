# gets / read / ungetc edges at EOF and with limits, on a pipe and on a TCP socket pair
# (CRuby's test/openssl/test_pair.rb runs the same checks on plain sockets), and to_enum on a socket
# must not call BasicSocket#send
require "socket"
def pairs
  r, w = IO.pipe
  yield :pipe, w, r
  r.close unless r.closed?
  svr = TCPServer.new("127.0.0.1", 0)
  c = TCPSocket.new("127.0.0.1", svr.connect_address.ip_port)
  s = svr.accept
  yield :tcp, c, s
  [c, s, svr].each { |x| x.close unless x.closed? }
end
pairs do |k, w, r|
  w << "abc\n\n$def123ghi:jk"; w.close
  p [k, r.gets, r.gets("$"), r.gets("123"), r.gets(":", 3), r.gets(1), r.gets(":"), r.gets, r.gets(0)]
end
pairs do |k, w, r|
  w << "abc\n\ndef"; w.close
  p [k, r.gets(nil, 0), r.gets(nil, 1), r.gets(nil), r.gets(nil, 0), r.gets(nil), r.gets(nil, 1)]
end
pairs do |k, w, r|
  w << "abc\n\ndef\n\nghi"; w.close
  p [k, r.gets("", 1), r.gets("", 2), r.gets(""), r.gets("")]
end
pairs do |k, w, r|
  w << "\n\nabc\n\n\n\ndef"; w.close
  p [k, r.gets("", 1), r.gets("", 3), r.read]
end
pairs do |k, w, r|
  w << "\n\nabc\n\n\n"; w.close
  p [k, r.gets(""), r.eof?]
end
pairs do |k, w, r|
  w << "abc"; w.close
  buf = +"garbage"
  p [k, r.read(10, buf), buf, r.read(10, buf), buf]
end
pairs do |k, w, r|
  w << "xy"; w.close
  r.ungetc(1)
  p [k, r.read(1)]
  p [k, (r.ungetc(258) rescue $!.class), (r.ungetc(-1) rescue $!.class)]
end
pairs do |k, w, r|
  r.close
  p [k, w.class, (w.readline(0) rescue $!.class), (w.readline rescue $!.class)] if k == :tcp
end
pairs do |k, w, r|
  w << "ab\ncd"; w.close
  p [k, r.to_enum(:each_char).to_a, r.closed?]
end
