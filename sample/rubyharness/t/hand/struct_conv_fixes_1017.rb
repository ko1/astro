# Struct (member checks, each_pair pairs, keyword_init inspect, non-ASCII name) and Kernel#String/Integer/Array under an overridden respond_to? (2026-10-17)
p((Struct.new(:a, {}) rescue $!), (Struct.new(:x=) rescue $!), (Struct.new(:"x==") rescue $!).class)
K = Struct.new(:a, :b, keyword_init: true); p K, K.inspect, Struct.new(:a, keyword_init: false).inspect.sub(/0x\h+/, "")
Struct.new("KWT", :a, keyword_init: true); p Struct::KWT, Class.new(K).inspect.sub(/0x\h+/, "")
o = Struct.new(:a, :b).new(1, 2); a = []; o.each_pair { |x| a << x }; p a, o.each_pair.to_a; o.each_pair { |k, v| a << k << v }; p a
p((o.each_pair(&->(k, v) { }) rescue $!.class))
s = Struct.new("R\u{e9}sum\u{e9}", :"r\u{e9}sum\u{e9}"); p s.new(42)
o = Object.new
def o.to_s = "o"; def o.to_str = "O"; def o.to_i = 42; def o.to_int = 7; def o.to_a = [1]; def o.to_ary = [2]
p String(o), Integer(o), Array(o)
def o.respond_to?(*) = false
p((String(o) rescue $!), (Integer(o) rescue $!), Array(o).map(&:class))
o2 = Object.new; def o2.respond_to?(m, priv = false) = (($log ||= []) << [m, priv]; m == :to_str); def o2.to_str = "S"; def o2.to_int = 3
p String(o2), (Integer(o2) rescue $!), $log
