# The deprecation warning for mutating a chilled literal names the call site (CRuby: "file:line: warning: ...").
Warning[:deprecated] = true
b = "foo"; b.upcase!
c = "foo"; c.concat("x")
d = "foo"; d.replace("y")
def m(s) = s.insert(0, "z")
m("lit")
e = "foo"; e.send(:<<, "q")
f = "foo"; [1].each { f.prepend("p") }
p [b, c, d, e, f]
