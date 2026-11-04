# binding.local_variable_set on an outer local from inside a block, by the kind of iterator (2026-11-04): it wrote the
# innermost env at the name's table position instead of the (depth, index) cell local_variable_get reads.  vs ruby.
def it = yield(1)
def a1; x = 0; it { binding.local_variable_set(:x, 5) }; x; end
def a2; x = 0; [1].each { binding.local_variable_set(:x, 5) }; x; end
def a3; x = 0; (1..1).map { binding.local_variable_set(:x, 5) }; x; end
def a4; x = 0; binding.local_variable_set(:x, 5); x; end
def a5; x = 0; b = nil; it { b = binding }; b.local_variable_set(:x, 5); x; end
def a6; x = 0; b = nil; [1].each { b = binding }; b.local_variable_set(:x, 5); x; end
def a7; x = 0; pr = proc { binding.local_variable_set(:x, 5) }; pr.call; x; end
def a8; x = 0; [1].each { x; binding.local_variable_set(:x, 5) }; x; end
def a9; x = 0; [1].each { eval("x = 5") }; x; end
p [a1, a2, a3, a4, a5, a6, a7, a8, a9]

def nest; x = 0; y = 1; [1].each { |i| z = 2; [2].each { |j| binding.local_variable_set(:x, 10); binding.local_variable_set(:z, 20); binding.local_variable_set(:j, 30); p [x, y, z, i, j] } ; p z }; [x, y]; end
p nest
def shadow; x = 0; [1].each { |x| binding.local_variable_set(:x, 9); p x }; x; end
p shadow
def closed; a = 1; b = 2; bs = nil; [1].each { |i| c = 3; bs = binding }; bs; end
cb = closed
cb.local_variable_set(:a, 11); cb.local_variable_set(:b, 12); cb.local_variable_set(:c, 13); cb.local_variable_set(:i, 14)
GC.start
p [:a, :b, :c, :i].map { |n| cb.local_variable_get(n) }
cb.local_variable_set(:fresh, 15)
p cb.local_variable_get(:fresh), cb.local_variable_defined?(:fresh), cb.eval("[a, b, c, i]")
def fresh_inside; x = 0; [1].each { b = binding; b.local_variable_set(:nw, 1); p b.local_variable_get(:nw) }; defined?(nw).inspect; end
p fresh_inside
