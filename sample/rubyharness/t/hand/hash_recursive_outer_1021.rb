# A cycle found inside #hash ends every call up to the outermost one, which answers its recursive hash
# (rb_exec_recursive_outer): a user #hash that calls super never resumes after it.
arr = []
obj = Struct.new(:foo, :visited).new(arr, false)
arr << obj
def obj.hash
  self[:visited] = true
  super
  raise "recursive_outer should short circuit intermediate calls"
end
p arr.hash.class, obj[:visited]
a = []; a << a; p a.hash == [[]].hash, a.hash.class
h = {}; h[:x] = h; p h.hash.class
b = [1, [2, [3]]]; p b.hash == [1, [2, [3]]].hash
x = []; y = [x]; x << y; p x.hash == y.hash
s = Struct.new(:a).new(nil); s.a = [s]; p s.hash.class
p [[1, 2], {a: [3]}].hash == [[1, 2], {a: [3]}].hash
r = catch(:t) { [Class.new { def hash = throw(:t, :thrown) }.new].hash }; p r
Car = Struct.new(:make, :model)
car = Car.new("Honda", "Accord"); sim = Car.new("Honda", "Accord")
car[:make] = car; sim[:make] = car
p car.hash == sim.hash
P = Struct.new(:a, :b); p P.new(1, [2]).hash == P.new(1, [2]).hash, P.new(1, [2]).hash == P.new(1, [3]).hash
