# Method#arity of a define_method'd proc counts the required parameters after *rest (|x, *y, z| is -3).
o = Object.new
o.define_singleton_method(:f, proc { |x, *y, z| })
o.define_singleton_method(:g, proc { |x, y = 1| })
o.define_singleton_method(:h, proc { |(a, b), *c, d| })
o.define_singleton_method(:k, proc { |x, y| })
p o.method(:f).arity, o.method(:g).arity, o.method(:h).arity, o.method(:k).arity
p o.method(:f).parameters
