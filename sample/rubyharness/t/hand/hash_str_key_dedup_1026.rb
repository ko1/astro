h = {}; x = {}
r = rand.to_s
h[%W(#{r}).join('')] = 1; x[%W(#{r}).join('')] = 1
p x.keys[0].equal?(h.keys[0]), h.keys[0].frozen?
k = +"abc"; h[k] = 2; k << "d"; p h.keys.last, h["abc"]
s = "zz" * 100; a = {}; b = {}; a[s.dup] = 1; b[s.dup] = 1; p a.keys[0].equal?(b.keys[0])
class S < String; end; h2 = {}; h2[S.new("q")] = 1; p h2.keys[0].class, h2.keys[0].frozen?
