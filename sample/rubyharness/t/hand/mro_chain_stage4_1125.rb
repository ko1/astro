# MRO の iclass 鎖 段 4（伝播）: すでに include / prepend したモジュールに後から include / prepend する形。koruby は鎖（__chain）、CRuby は ancestors を出す（11/25）
def lst(k, names)
  l = k.respond_to?(:__chain, true) ? k.send(:__chain) : k.ancestors
  l.compact.take_while { _1 != Object }.map { |a| a.equal?(k) ? :S : (names[a] || :K) }.join(",")
end
def mk(n) = Array.new(n) { Module.new }
names = {}
# 3 levels: M in K, K in C, then M.include N
m, k, n = mk(3); c = Class.new; names = { m => :m, k => :k, n => :n }
k.include m; c.include k; m.include n
puts lst(c, names)
# late prepend into an included module, a module that already prepends, twice
m, p1, p2 = mk(3); c = Class.new; names = { m => :m, p1 => :p1, p2 => :p2 }
c.include m; m.prepend p1; m.prepend p2
puts lst(c, names)
# the same module included twice in a class (through two modules), then a late include into it
m, a, b, n = mk(4); c = Class.new; names = { m => :m, a => :a, b => :b, n => :n }
a.include m; b.include m; c.include a; c.include b; m.include n
puts lst(c, names)
# a module with its own prepend included in a class and a module, then late include
m, p, x, n = mk(4); m.prepend p; k = Class.new; mod = Module.new; k.include m; mod.include m; names = { m => :m, p => :p, x => :x, n => :n, mod => :mod }
m.include n
puts lst(k, names), lst(mod, names)
# the module added late is already behind: skipped; and in front (prepended): the origin walk
m, p, n = mk(3); m.prepend n; c = Class.new; c.include m; names = { m => :m, p => :p, n => :n }
m.include n
puts lst(c, names)
# subclasses: the superclass's chain holds the module
m, n = mk(2); sup = Class.new; sub = Class.new(sup); sup.include m; names = { m => :m, n => :n }
m.include n
puts lst(sub, names)
# extend (singleton) and a late include into the extended module
m, n = mk(2); o = Object.new; o.extend(m); m.include n; names = { m => :m, n => :n }
puts o.singleton_class.respond_to?(:__chain, true) ? lst(o.singleton_class, names) : o.singleton_class.ancestors.take_while { _1 != Object }.map { |a| names[a] || :S }.join(",")
# dup: the copy is an includer too
m, n = mk(2); c = Class.new; c.include m; d = c.dup; m.include n; names = { m => :m, n => :n }
puts lst(c, names), lst(d, names).gsub(/\bS\b/, "S")
# a seeded random sequence (late include / prepend), the same on CRuby and koruby
rng = Random.new(2026)
300.times do |i|
  ms = mk(5); c0 = Class.new; c1 = Class.new(c0); c2 = Class.new(c1)
  nm = {}; ms.each_with_index { |x, j| nm[x] = "M#{j}" }; [c0, c1, c2].each_with_index { |x, j| nm[x] = "C#{j}" }
  ts = ms + [c0, c1, c2]
  rng.rand(3..10).times do
    t = ts[rng.rand(ts.size)]; x = ms[rng.rand(ms.size)]
    begin; t.public_send(rng.rand(4) == 0 ? :prepend : :include, x); rescue ArgumentError, TypeError; end
  end
  puts [c0, c1, c2].map { |k2| (k2.respond_to?(:__chain, true) ? k2.send(:__chain) : k2.ancestors).compact.take_while { _1 != Object }.map { |a| a.equal?(k2) ? "S" : nm[a] }.join(",") }.join(" | ")
end
# churn: classes and modules made and dropped while includers / modules die in the same cycles
base = mk(4)
200.times do
  m1, m2 = mk(2)
  ks = Array.new(10) { Class.new { include m1 } }
  m1.include base[0]; m1.prepend base[1]; m2.include m1; ks.first.include m2
  GC.start if rand(50) == 0
end
GC.start
m = Module.new; ks = Array.new(5) { Class.new { include m } }
GC.start; GC.start
m.include base[2]
puts ks.map { |x| (x.respond_to?(:__chain, true) ? x.send(:__chain) : x.ancestors).compact.take_while { _1 != Object }.size }.join(",")
puts :done
