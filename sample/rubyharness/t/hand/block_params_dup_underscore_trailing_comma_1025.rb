# Block params with a repeated `_` and a trailing comma (`|_, _, _, type,|`, rdoc darkfish templates) (2026-10-25).
p [[1,2,3,4]].select { |_, _, _, type,| type == 4 }
p [[1,2,3,4]].map { |_, _, x| x }
p [[1,2,3,4]].map { |_, _, x,| x }
p [[1,2,3,4]].map { |_, a, _, b| [a, b] }
p [[1,2,3,4]].map { |a, _, _, *r| [a, r] }
p [[1,2,3,4]].map { |_a, _a, x,| x }
p [[1,2]].each_with_object([]) { |(_, _), m| m << 1 }
def dm(_, _, x,) = x rescue nil
p proc { |_, _, x,| x }.call(1, 2, 3), proc { |_, _, x,| x }.arity, lambda { |_, _, x| x }.parameters
