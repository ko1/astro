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

# Bignum / 範囲外の Float の index は RangeError（CRuby の NUM2LONG。監査 11/25）
mb = /(a)(b)?(?<x>c)?/.match("ac")
bg = 2**64
t(:g1) { mb[bg] }
t(:g2) { mb[-bg] }
t(:g3) { mb[bg, 1] }
t(:g4) { mb[1, bg] }
t(:g5) { mb[bg..bg+1] }
t(:g6) { mb[1..bg] }
t(:g7) { mb[-bg..1] }
t(:g8) { mb.values_at(bg) }
t(:g9) { mb.values_at(-bg) }
t(:g10) { mb.values_at(1..bg) }
t(:g11) { mb.values_at(bg..bg+1) }
t(:g12) { mb.begin(bg) }
t(:g13) { mb.end(-bg) }
t(:g14) { mb.offset(bg) }
t(:g15) { mb.byteoffset(bg) }
t(:g16) { mb.bytebegin(bg) rescue $!.class }
t(:g17) { mb[2**62] }
t(:g18) { mb[2**31] }
t(:g19) { mb[1.5] }
t(:g20) { mb[bg.to_f] }
t(:g21) { mb[nil] }
t(:g22) { mb["a"] }
t(:g23) { mb[:x] }
t(:g24) { mb[(1..bg) % 2] }

# Float の index（NaN / Inf の表示）と、符号つきの名前の呼び出し（監査 11/25）
mf = /(a)(b)?(?<x>c)?/.match("ac")
t(:f1) { mf[Float::NAN] }
t(:f2) { mf[Float::INFINITY] }
t(:f3) { mf[-Float::INFINITY] }
t(:f4) { mf[1e19] }
t(:f5) { mf[-1e19] }
t(:f6) { mf[1.5e300] }
t(:f7) { mf[1e-5 * 2**70] }
t(:f8) { mf.values_at(Float::NAN) }
t(:f9) { mf.begin(Float::INFINITY) }
t(:f10) { mf[1, Float::NAN] }
