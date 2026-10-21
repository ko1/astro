# A Hash past the index threshold whose keys are default-#hash objects probes kindex by their #hash (object_id
# based); delete / shift / a later #hash definition / rehash / compare_by_identity / GC keep the answers.
objs = Array.new(40) { Object.new }
h = {}
objs.each_with_index { |o, i| h[o] = i }
p h.size, h[objs[7]], h.key?(objs[39]), h[Object.new], h.delete(objs[3]), h.size, h[objs[4]]
h.shift; p h.size, h[objs[5]]
k = Class.new
ks = Array.new(30) { k.new }; hh = {}; ks.each { |x| hh[x] = 1 }
k.class_eval { def hash = 1; def eql?(o) = true }
p hh[ks[0]], hh[k.new], hh.size
hh.rehash; p hh.size, hh[ks[1]]
m = {}; 20.times { |i| m[i] = i }; 20.times { m[Object.new] = 0 }; o = Object.new; m[o] = :x; p m[o], m[3], m.size
cls = Array.new(20) { Class.new }; ch = {}; cls.each { |c| ch[c] = c.object_id }; p ch[cls[11]] == cls[11].object_id
s = Set.new(objs); p s.include?(objs[10]), s.include?(Object.new), s.size
x = objs[0]; h2 = {x => 1}; 30.times { h2[Object.new] = 2 }; GC.start; GC.compact rescue nil; p h2[x]
cb = {}; objs.each { |q| cb[q] = 1 }; cb.compare_by_identity; p cb[objs[2]], cb.size
fr = objs.to_h { |q| [q, 1] }; p fr[objs[30]], fr.size
big = Array.new(5000) { Object.new }; bh = {}; big.each_with_index { |o, i| bh[o] = i }; p bh[big[4321]], big.group_by { |o| o }.size, Set.new(big).size, big.tally.size
