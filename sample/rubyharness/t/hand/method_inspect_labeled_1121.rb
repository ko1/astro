c = Class.new { def foo(a, b = 1) = 1 }
def c.inspect = "Labeled"
o = c.new
p((o.method(:foo).inspect).gsub(/0x\h+/, "X"))
p((c.instance_method(:foo).inspect).gsub(/0x\h+/, "X"))
d = Class.new(c)
def d.inspect = "Sub"
p((d.new.method(:foo).inspect).gsub(/0x\h+/, "X"))
p((d.new.method(:to_s).inspect).gsub(/0x\h+/, "X"))
e = Class.new { def bar = 1 }
p e.new.method(:bar).inspect.sub(/0x\h+/, "X")
class Named; def x = 1; end
p((Named.new.method(:x).inspect).gsub(/0x\h+/, "X"))
GC.start
p(([1].method(:map).inspect).gsub(/0x\h+/, "X"))
