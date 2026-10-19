# Enumerators name their receiver; a repeated StopIteration's cause is the first; dup during external iteration
p (0..10).each_cons(2), (0..10).each_cons(2).size, (0..10).each_cons(2).first(2)
p({a: 1, b: 2}.each_with_index, {a: 1, b: 2}.each_with_index.to_a)
p [1, 2].each_entry, {a: 1}.each_entry, (1..2).each_entry, (1..2).each_entry.size, [1, 2].each_entry.to_a

e = [1].each
res = e.each {}
e.next
x0 = (e.peek rescue $!)
x1 = (e.next rescue $!)
x2 = (e.next rescue $!)
p x0.class, x0.cause, x0.result.equal?(res)
p x1.equal?(x0), x1.cause.equal?(x0), x2.cause.equal?(x0), x1.result
e.rewind
p e.next
p((e.next rescue $!).cause)

o = Object.new
def o.foo(*a) = a.each { yield _1 }
p o.to_enum(:foo, 1, 2, 3).dup.to_a
g = o.to_enum(:foo, 1, 2, 3)
p g.next
begin
  g.dup
rescue TypeError => t
  p t.message
end
g.rewind
p g.dup.to_a
