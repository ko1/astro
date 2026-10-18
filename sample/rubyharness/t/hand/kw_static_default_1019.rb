# a keyword's literal default is in place before any default expression runs (CRuby's static keywords)
o = Object.new
def o.s(a = eval('b'), b = 1) = [a, b]
def o.c(a = eval('b'), b = eval('kw'), kw: eval('kw2'), kw2: 3) = [a, b, kw, kw2]
def o.k(a: eval('b'), b: eval('kw'), kw: eval('kw2'), kw2: 3) = [a, b, kw, kw2]
def o.k2(x = 1, kw: eval("kw2"), kw2: 3) = [x, kw, kw2]
def o.k3(x = eval("kw2"), kw2: :s, kw3: "t") = [x, kw2, kw3]
def o.k4(x = eval("kw3"), kw2: :s, kw3: "t") = [x, kw2, kw3]
p o.s, o.c, o.c(kw2: 9), o.c(1, kw: 2), o.k, o.k2, o.k2(5), o.k2(kw2: 7), o.k3, o.k3(kw2: 1), o.k4
