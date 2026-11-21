s = String.new(capacity: 100); p s, s.encoding, s.frozen?
s << "abc"; p s
t = String.new("xy", capacity: 1000); p t; t << "z" * 5; p t
u = String.new(capacity: 10, encoding: "ASCII-8BIT"); p u.encoding
v = String.new("q", encoding: "EUC-JP", capacity: 50); p v.encoding, v
w = String.new(capacity: -1) rescue p $!
x = String.new(capacity: 2.5); p x rescue p $!
