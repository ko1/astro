x = Struct.new(:ary).new
def x.to_str
  ary[2] = [0, 1, 2]
  "z"
end
x.ary = ["a", "b", "c", x]
p x.ary.join("")
y = Struct.new(:ary).new
def y.to_str
  ary.clear
  ary[0] = "b"
  "z"
end
y.ary = Array.new(1023) { "a" } << y
p y.ary.join("")
z = Object.new; def z.to_str = "Z"
p ["a", z, 1, [2, [z]]].join("-")
ary = [Object.new]
fmt = "c" * 10
obj = Object.new
obj.define_singleton_method(:to_int) { fmt.clear; 0 }
p((begin; [obj].pack(fmt); rescue => e; [e.class, e.message]; end))
