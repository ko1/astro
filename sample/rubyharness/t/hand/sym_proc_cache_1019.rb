# Symbol#to_proc and a literal &:sym hand back the same Proc for a symbol (CRuby's sym_proc_cache)
def pr(&b) = b
x = pr(&:itself)
p x.equal?(pr(&:itself)), x.equal?(:itself.to_proc), :upcase.to_proc.equal?(:upcase.to_proc), x.lambda?, x.arity
p %w[a b].map(&:upcase), :itself.to_proc.call(3), (:foo.to_proc.call(1) rescue $!.class)
syms = (1..200).map { |i| :"s#{i}" }
procs = syms.map(&:to_proc)
p procs.zip(syms).all? { |pc, s| pc.call(Struct.new(s).new(7)) == 7 }
GC.start
p :upcase.to_proc.call("q"), pr(&:size).call([1, 2])
