# 範囲の終端が long の上限（2**63-1、koruby では Bignum）: a[0..m] / a[-1..m] / slice! / []= / values_at / byteslice / caller / a[(0..m) % 2] で +1 や b + len が溢れて [] ・止まらない・SEGV・abort になっていた（test_array の test_range_with_len_max_end、11/24）
a = [1, 2]
def t = (yield rescue [$!.class, $!.message])
m = 2**63 - 1
p a[0..m], a[1..m], a[-1..m], a[0...m], a[0..2**62], a.slice(0..m), a[2..m], a[3..m]
p a[0..-m], a[0...-m], a[-2..-m], [][0..m], [][0..-m]
p((a[0..2**64] rescue $!.message))
b = (1..10).to_a
p b[3..m], b[-3..m], b[3...m]
p t { a = [1, 2, 3]; [a.slice!(1..m), a] }
p t { a = [1, 2, 3]; a[1..m] = 9; a }
p t { [1, 2, 3].values_at(1..m) }
p t { [1, 2, 3].fill(0, 1..m).size }
p t { "abc"[1..m] }, t { "abc".byteslice(1..m) }, t { s = +"abc"; [s.slice!(1..m), s] }
p t { s = +"abc"; s[1..m] = "z"; s }
p t { (1..m).first(2) }, t { [1, 2, 3].first(m) } 
p t { a = [1, 2, 3]; a[5..7] = 1; a }, t { a = [1, 2, 3]; a[1...-m] = 0; a }, t { "abc"[1..-m] }, t { "abc"[-m..1] }
p t { caller(0..m).class }, t { [1, 2, 3].values_at(0..m) }, t { [1, 2, 3].values_at(1..5) }, t { [1, 2, 3].values_at(1..2**62) }
p t { "abc".byteslice(1, m) }, t { "abc".byteslice(1, 2**31) }, t { "abc".byteslice(0...m) }, t { "abc".byteslice(-1..m) }, t { "abc".byteslice(3..m) }
p t { a[(0..m) % 1] }, t { a[(0..m) % 2] }, t { a[(1..m) % 2] }, t { a[(0..2**62) % 2] }, t { a[(0..10) % 2] }, t { a[(0...m) % 3] }, t { [1,2,3,4,5][(1..m) % 2] }
