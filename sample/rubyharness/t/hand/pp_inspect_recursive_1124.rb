# pp の再帰の印を C の Array#inspect / Hash#inspect も見る（要素の #inspect が中で外側を inspect すると [...]）・例外や sharing_detection の後に印が残らない（test_pp の test_withinspect、11/24）
require "pp"
class HasInspect; def initialize(a) = @a = a; def inspect = "<inspect:#{@a.inspect}>"; end
a = []
a << HasInspect.new(a)
print PP.pp(a, ''.dup), a.inspect, "\n"
h = {}; h[:k] = HasInspect.new(h)
print PP.pp(h, ''.dup), h.inspect, "\n"
b = [1, [2, 3]]; b << b
print PP.pp(b, ''.dup)
x = [1,2]; y = [x, x]; print PP.pp(y, ''.dup); p x == x.dup, [x].hash == [x.dup].hash
PP.sharing_detection = true; print PP.pp(y, ''.dup); PP.sharing_detection = false
p a.inspect, (a == [a.first])
class Boom; def pretty_print(q) = raise("boom"); end
a = [1, Boom.new]
begin; PP.pp(a, ''.dup); rescue => e; p e.message; end
p a.inspect.start_with?("[1, #<Boom"), a == [1, a[1]], a.hash == [1, a[1]].hash
b = [1]; b2 = [b, b]
PP.sharing_detection = true; PP.pp(b2, ''.dup); PP.sharing_detection = false
p b.inspect, b2.inspect
