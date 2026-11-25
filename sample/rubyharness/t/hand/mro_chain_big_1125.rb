# MRO の iclass 鎖 段 1: 130 個を超える鎖（スタックの buffer を使わない側）と、鎖の Array が足りなくなって伸びる側（11/25）
mods = Array.new(300) { |i| Module.new { define_method("f#{i}") { i } } }
k = Class.new
mods.each { |m| k.include m }
p k.ancestors.size, k.ancestors.first == mods[299], k.ancestors[299] == mods[0], k.new.f7
j = Class.new(k)
mods.first(40).each { |m| j.prepend m }          # already in k: prepend keeps them in front
p j.ancestors.size
big = Module.new
mods.first(200).each { |m| big.include m }
c2 = Class.new { include big }
p c2.ancestors.size, c2.ancestors[1] == big, c2.new.f199
m = Module.new { include big }
d = Class.new { include m; prepend big }
p d.ancestors.size
GC.start
p [k, j, c2, d].map { |x| x.ancestors.size }
