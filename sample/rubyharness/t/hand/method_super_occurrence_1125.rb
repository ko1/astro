# 継承順に 2 回出るモジュールの 2 回目の Method を呼ぶと、中の super がその出現の次から辿る（#call / bind_call / to_proc / unbind.bind、todo の「2 回目の Method の super」、11/25）
def t(l); r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message]; end
c = Class.new { def m = [:c] }
sc = Class.new(c) { def m = [:sc] + super }
mm = Module.new { def m = [:M] + super }
c.prepend mm
sc.prepend mm
o = sc.new
t(:call)      { o.m }
t(:meth)      { o.method(:m).call }
t(:sm1)       { o.method(:m).super_method.call }
t(:sm2)       { o.method(:m).super_method.super_method.call }
t(:sm3)       { o.method(:m).super_method.super_method.super_method.call }
t(:sm3owner)  { [o.method(:m), o.method(:m).super_method, o.method(:m).super_method.super_method, o.method(:m).super_method.super_method.super_method].map { _1.owner.inspect[0,12] } }
t(:unbound)   { o.method(:m).super_method.super_method.unbind.bind_call(o) }
t(:unbound2)  { o.method(:m).super_method.super_method.unbind.bind(o).call }
t(:to_proc)   { o.method(:m).super_method.super_method.to_proc.call }
t(:sym_call)  { o.method(:m).super_method.super_method.public_send(:call) }
t(:arity)     { o.method(:m).super_method.super_method.arity }
t(:ancestors) { sc.ancestors.take(5).map { _1.inspect[0,10] } }
# three times
m3 = Module.new { def m = [:M3] + super }
a = Class.new { def m = [:a] }
b = Class.new(a) { def m = [:b] + super }
d = Class.new(b) { def m = [:d] + super }
a.prepend m3; b.prepend m3; d.prepend m3
x = d.new
t(:three) { x.m }
meth = x.method(:m)
chain = []
8.times { chain << meth; meth = meth.super_method; break unless meth }
t(:three_chain) { chain.map { |mt| mt.call } }
