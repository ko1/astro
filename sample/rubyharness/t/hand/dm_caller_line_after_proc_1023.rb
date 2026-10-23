# The caller line of a define_method'd method called right after `proc {}` in the same frame: node_make_proc staged a
# line-0 link for a possible user-defined #proc and left it set, so the method body linked through it and
# caller / caller_locations had no line (rspec's it_behaves_like then failed on `match(caller.first).captures`).
class G
  define_singleton_method(:ibl) { |*a, &b| caller_locations(1, 1)[0].lineno }
  define_singleton_method(:ib0) { caller.first[/:(\d+):/, 1].to_i }
end
def m1
  q = proc { 1 }
  G.ibl(1)
end
def m2
  l = lambda { 1 }
  [G.ibl(1), G.ib0]
end
def m3
  x = 1
  q = proc { x }
  [G.ibl(1), (raise "e" rescue $!.backtrace[0][/:(\d+):/, 1].to_i)]
end
p m1, m2, m3
q = proc { 2 }
p G.ibl(1)
