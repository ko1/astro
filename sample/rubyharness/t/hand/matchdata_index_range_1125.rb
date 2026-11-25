# MatchData#[] / #values_at / #begin / #end / #offset / #byteoffset: 範囲の終端が long の上限でも溢れない・int に収まらない index は RangeError・values_at の範囲は始点が個数を超えても nil で埋める（test_regexp の test_match_aref、11/25）
def t(l) = (begin; r = yield; p [l, r.is_a?(Array) && r.size > 12 ? [:size, r.size, r.uniq] : r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
m = /(...)(...)(...)(...)?/.match("foobarbaz")   # 番号付き
mx = 2**63 - 1
t(:a1) { m[1..mx] }
t(:a2) { m[1...mx] }
t(:a3) { m[0..mx] }
t(:a4) { m[1, mx] }
t(:a5) { m[-2, mx] }
t(:a6) { m[-mx..2] }
t(:a7) { m[(-2**63)..1] }
t(:a8) { m.values_at(1..mx) }
t(:a9) { m.values_at(0, 1..2, 3..mx) }
t(:a10) { m.values_at(-11..1) }
t(:a11) { m.values_at(mx..mx) }
t(:a13) { m[mx] }
t(:a14) { m[mx, 1] }
t(:a15) { m[-mx, 1] }
t(:a16) { m[1..] }
t(:a17) { m[..2] }
t(:a18) { m[(1..mx) % 2] }
t(:a20) { m.captures.size }
m = /(...)(...)(...)(?<x>...)?/.match("foobarbaz")   # 名前付き（番号の括弧は捕捉しない）
t(:b1) { m.values_at(5..9) }
t(:b2) { m.values_at(6..9) }
t(:b3) { m.values_at(100..200) }
t(:b4) { m.values_at(mx..mx) }
t(:b5) { m.values_at(2**31..2**31+1) }
t(:b6) { m.values_at(2**32..2**32+1) }
t(:b7) { m.values_at(2**40..2**40) }
t(:b8) { m.values_at(-6..1) }
t(:b9) { m.values_at(-5..1) }
t(:b10) { m[mx] }
t(:b11) { m[2**31] }
t(:b12) { m[2**31 - 1] }
t(:b13) { m[2**32] }
t(:b14) { m[-2**31] }
t(:b15) { m[-2**31 - 1] }
t(:b16) { m[-mx - 1] }
t(:b17) { m.byteoffset(mx) }
t(:b18) { m.byteoffset(2**31) }
t(:b19) { m.byteoffset(6) }
t(:b20) { m.byteoffset(-1) }
t(:b21) { m.begin(mx) }
t(:b22) { m.begin(2**31) }
t(:b23) { m.end(2**32) }
t(:b24) { m.offset(2**31) }
t(:b25) { m.values_at(2**31) }
t(:b26) { m.values_at(mx) }
t(:b27) { m.values_at(-mx) }
t(:b28) { m[1, 2**31] }
t(:b29) { m[2**31, 1] }
t(:b30) { m[2**40, 1] }
