# Ractor.make_shareable of a C-level proc: Symbol#to_proc becomes shareable; Hash#to_proc / Method#to_proc are
# RuntimeError "not supported yet" (CRuby, Bug #21775).
pr = Ractor.make_shareable(:s.to_proc); p Ractor.shareable?(pr), pr.frozen?
[Hash.new{}.to_proc, method(:puts).to_proc].each { |x| begin; Ractor.make_shareable(x); rescue => e; p [e.class, e.message]; end }
p Ractor.shareable?(Ractor.make_shareable(proc { 1 }.then { |q| nil }))
