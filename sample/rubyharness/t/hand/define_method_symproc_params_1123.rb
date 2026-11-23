# define_method(:m, &:sym) のメソッドの parameters は Symbol#to_proc と同じ [[:req], [:rest]]、引数なしで呼ぶと "no receiver given"（test_symbol の test_to_proc_iseq）
c = Class.new {define_method(:klass, :class.to_proc)}
m = c.instance_method(:klass)
p m.source_location, m.parameters, m.arity
p((c.new.klass rescue $!))
p((c.new.klass(1) rescue $!))
pr = :to_s.to_proc; p pr.parameters, pr.parameters(lambda: true), pr.arity, pr.lambda?
p :upcase.to_proc.call("a"), Class.new { define_method(:u, &:upcase) }.instance_method(:u).arity
