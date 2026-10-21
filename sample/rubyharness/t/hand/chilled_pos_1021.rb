# Where a chilled-literal warning points: an inline `<<`, a method call, a method in another frame.
Warning[:deprecated] = true
def Warning.warn(m, **) = puts(m.sub(/\A.*?:(\d+):/, 'L\1:'))
s = "foo"
s << "bar"
t = "x"
t.concat("y")
def mut(v) = v << "!"
mut("z")
u = "w"; u.replace("q")
p s, t, u
