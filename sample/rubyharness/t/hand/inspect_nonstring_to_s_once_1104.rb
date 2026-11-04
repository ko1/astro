# An element whose #inspect returns a non-String, and whose #to_s does too (2026-11-04): Array#inspect / Hash#inspect ask #to_s
# once and fall back to the default "#<C:0x...>" of that value (rb_obj_as_string), never #to_str; a #to_s that does return a
# String is used; a raise in #to_s propagates.
class O; def initialize = @n = 0; attr_reader :n; def inspect = self; def to_s = (@n += 1; self); def to_str = raise("to_str"); end
class P; def inspect = 42; end
class Q; def inspect = Object.new.tap { |x| def x.to_s = "q-to_s" }; end
class R; def inspect = Object.new.tap { |x| def x.to_s = raise(ArgumentError, "boom") }; end
o = O.new
p [o].inspect.sub(/0x\h+/, "X"), o.n
o2 = O.new
p({ k: o2 }.inspect.sub(/0x\h+/, "X"), o2.n)
p [P.new].inspect, [Q.new].inspect
begin; [R.new].inspect; rescue ArgumentError => e; p e.message; end
