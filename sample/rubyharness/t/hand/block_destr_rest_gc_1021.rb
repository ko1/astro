# A destructuring param with a *rest (|(a, *b), m|) allocates while binding: the other yielded values must
# already be in rooted cells (they were read afterwards from the caller's C array; m came out nil under STRESS).
memo = "memo" * 10
r = []
[[1, 2, 3], [4, 5, 6]].each_with_object(memo) { |(a, *b), m| r << [a, b, m.equal?(memo), m.size] }
p r
r2 = []
[[[1, 2, 3], "x" * 20], [[4, 5], "y" * 20]].each { |(a, *b), c| r2 << [a, b, c] }
p r2
h = { [1, 2, 3] => "v" * 30 }
r3 = []; h.each { |(a, *b), v| r3 << [a, b, v] }; p r3
r4 = []; [[1, 2, 3]].each_with_index { |(a, *b), i| r4 << [a, b, i] }; p r4
def y2 = yield([7, 8, 9], "z" * 25)
r5 = []; y2 { |(a, *b), c| r5 << [a, b, c] }; p r5
