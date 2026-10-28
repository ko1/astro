# set gem test_eq (2026-10-28, l/m/n): sets reaching themselves — #hash alike across the cycle (the cycling element
# counts as 0, as CRuby's rb_hash), and #== / #eql? through Set::SubclassCompatible end (a pair compared again is equal)
s = Set[1, 2]; s << s; s.reset
t = Set[1, 2, Set[1, 2, s]]
inner = t.find { |e| e.is_a?(Set) }
p s.hash == t.hash, s.hash == inner.hash, Set[s].hash == s.hash, [s].hash == [t].hash
p s == t, t == s, s.eql?(t), Set[s].include?(t), { s => 1 }[t]
c = Class.new(Set)
c1 = c[1, 2]; c1 << c1; c1.reset
p c1 == t, t == c1, c1 == s, c1.eql?(t)
set1 = c["a", "b"]; set1.add(set1).reset
set2 = Set["a", "b", Set["a", "b", set1]]
p set1 == set2, set2 == set1
p Set[1, 2].hash == Set[2, 1].hash, Set[1, 2] == Set[1, 3], Set[Set[1]] == Set[Set[1.0]]
