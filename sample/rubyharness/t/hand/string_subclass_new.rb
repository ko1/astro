# String subclass .new goes through String#initialize (a #to_str source, the enc keyword, the TypeError).
c = Class.new(String)
p c.new(encoding: "euc-jp").encoding, String.new(encoding: "euc-jp").encoding
p((c.new(1) rescue $!), (String.new(1) rescue $!))
s = c.new("mystring" * 10); s.__send__(:initialize, capacity: 3); p s
