# combination / permutation / repeated_* with a block stream one tuple at a time over a snapshot (2026-10-18)
a = [1, 2, 3, 4]
%i[combination permutation repeated_combination repeated_permutation].each do |m|
  [-1, 0, 1, 2, 3, 4, 5].each do |k|
    r = []; ret = a.send(m, k) { |x| r << x }
    p [m, k, r, ret.equal?(a), a.send(m, k).to_a == r, a.send(m, k).size]
  end
end
p [].combination(0).to_a, [].permutation(0).to_a, [].repeated_combination(0).to_a, [].repeated_permutation(1).to_a, [].permutation.to_a, [1,2].permutation.to_a
p((0..100).to_a.combination(50) { break :called }, (0..30).to_a.permutation(15) { break 1 }, (0..30).to_a.repeated_combination(15) { break 2 }, (0..30).to_a.repeated_permutation(10) { break 3 })
x = [*0..10]; n = 0; x.combination(3) { |*, y| x.clear; n += 1 }; p n
x = [1, 2, 3]; r = []; x.permutation(2) { |e| x << 9 if x.size < 6; r << e }; p r.size, x
