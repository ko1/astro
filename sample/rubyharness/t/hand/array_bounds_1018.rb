# Array#* and []= past the 32-bit length raise instead of looping, [] * huge is [], cycle stops when the block empties the array (2026-10-18)
def t = (yield rescue $!)
p t { [0,0,0,0] * (2**61) }, ([] * (2**61)).size, [1,2] * 3, [1] * 0, t { [1] * -1 }
L = 2**63-1
p t { [0][-2] = 1 }, t { [0][L] = 2 }, t { [0][(L + 1) / 2 - 1] = 2 }, t { [0][L..-1] = 2 }, t { [0][L..] = 2 }
a = []; [0, 1, 2].cycle do |i| a << i; break if a.size == 10; end; p a; a = [0, 1, 2]; p(a.cycle { a.clear }); b = [1, 2]; p(b.cycle(3) { b.pop })
