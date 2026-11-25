# WeakMap#each / each_key / each_value は、ブロックが消した項目を飛ばす（test_weakmap の test_each_skips_entries_deleted_during_iteration、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
def mk(n) = (ks = n.times.map { |i| "k#{i}".dup }; wm = ObjectSpace::WeakMap.new; ks.each { |k| wm[k] = k }; [wm, ks])
%i[each_key each_value each each_pair].each do |m|
  t { wm, ks = mk(5); seen = []; wm.send(m) { |*a| wm.delete(ks.last) if seen.empty?; seen << a.first }; seen.map(&:to_s) }
end
t { wm, ks = mk(5); seen = []; wm.each { |k, v| wm.delete(ks[2]) if seen.empty?; seen << k }; seen }
t { wm, ks = mk(5); seen = []; wm.each_key { |k| seen << k; wm.delete(k) }; seen }
t { wm, ks = mk(5); seen = []; wm.each_value { |k| seen << k; wm.delete(k) }; seen.size }
t { wm, ks = mk(3); wm.each_key { |k| wm.delete(k); wm[k] = 1 }; wm.size }
