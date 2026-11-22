# MRO with include / prepend combinations: an included module's own prepends are part of that include (no second copy), the prepended area holds a module once.
# CRuby decides some shapes by history (include before / after prepend), which koruby's lists do not keep: those are left out

c = Class.new { def m = [:c] }
sc = Class.new(c) { def m = [:sc] + super }
m = Module.new { def m = [:m] + super }
sc.include m
sc.prepend m
sc.prepend m
p sc.new.m

c = Class.new { def m = [:c] }
sc = Class.new(c) { def m = [:sc] + super }
m0 = Module.new { def m = [:m0] + super }
m1 = Module.new { def m = [:m1] + super }
m1.prepend m0
sc.include m1
sc.prepend m1
p sc.new.m
sc.prepend m
p sc.new.m
sc.prepend m1
p sc.new.m

module A; end; module B; end; module C; end
class X; include A; include B; end; p X.ancestors.first(4)
module B; include A; end; class Y; include B; end; p Y.ancestors.first(4)
class Z; include A; end; module A; include C; end; class Z; include A; end; p Z.ancestors.first(4)
module P; end; class W; prepend P; include P; end; p W.ancestors.first(4)
class V; include P; prepend P; end; p V.ancestors.first(4)
module Q; end; module R; include Q; end; class U; include Q; include R; end; p U.ancestors.first(5)
class T2; prepend A; prepend B; end; p T2.ancestors.first(4)
class S2 < X; include A; end; p S2.ancestors.first(5)
def nm(k, h) = k.ancestors.take_while { _1 != Object }.map { h[_1] || :K }
q = Module.new; r = Module.new { prepend q }; s = Module.new { include r }
h = { q => :q, r => :r, s => :s }
p nm(Class.new { include s }, h)
p nm(Class.new { include r; include s }, h)
p nm(Class.new { include s; include r }, h)
x = Module.new; y = Module.new { prepend x; include x }
p nm(Class.new { include y }, { x => :x, y => :y })
z = Module.new { include r }
