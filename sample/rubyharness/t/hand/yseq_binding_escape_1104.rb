# korb_yseq keeps the outer env / frame link from its init (2026-11-04): the outer frame escaping mid-loop (binding,
# proc, eval through a binding) and a forwarded Proc whose env closes before / while it is yielded.  vs ruby.
def lit
  x = 0; bs = []; ps = []
  (1..3).map { |i| x += i; bs << binding; ps << proc { x }; GC.start if i == 2; x }.then { |r| p r }
  bs[0].eval("x = 100")
  p x, ps.map(&:call), bs.map { |b| b.local_variable_get(:x) }
  [1, 2].each { |i| binding.eval("x += #{i}") }
  p x
  1.upto(3) { |i| eval("x += #{i}") }
  p x
  bs
end
bs = lit
p bs.map { |b| b.local_variable_get(:x) }

def mk(base) = proc { |v| base += v; binding }
pr = mk(10)
p [1, 2, 3].map(&pr).map { |b| b.local_variable_get(:base) }
GC.start
p (1..3).map(&pr).map { |b| b.local_variable_get(:base) }
p 1.step(5, 2).map(&pr).size, pr.call(0).local_variable_get(:base)

def fwd_live
  y = 0
  q = proc { |v| y += v; GC.start if v == 2; binding }
  r = [1, 2, 3].reverse_each(&q).to_a
  p y, [[1, 2], [3, 4]].each_slice(1).flat_map { |(a, b)| [a, b] }
  w = proc { |a, b| y += a * b; binding }
  p [[1, 2], [3, 4]].map(&w).map { |b| b.local_variable_get(:y) }, y
  q
end
q = fwd_live
p (1..2).map(&q).map { |b| b.local_variable_get(:y) }
