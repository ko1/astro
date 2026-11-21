module CV; @@cv = :cv; end
g = Object.new
def g.m = defined?(@@cv)
g.extend(CV)
p g.m
k = Object.new
k.singleton_class.class_eval { def t = (defined?(@@cv) ? @@cv : :none) }
k.extend(CV)
p k.t
class X
  @@x = 1
  p defined?(@@x), defined?(@@nope)
  def i = [defined?(@@x), defined?(@@nope)]
  def self.s = defined?(@@x)
  [1].each { p defined?(@@x) }
  define_method(:dm) { defined?(@@x) }
end
p X.new.i, X.s, X.new.dm
p [1].map { defined?(@@x) }
Class.new { def u = defined?(@@x) }.new.then { p _1.u }
o = Object.new
o.instance_eval { p defined?(@@x) }
X.class_eval { p defined?(@@x) }
X.class_eval("p defined?(@@x)")
module M; @@m = 2; def self.q = [1].map { defined?(@@m) }; end
p M.q
p defined?(@@top)
