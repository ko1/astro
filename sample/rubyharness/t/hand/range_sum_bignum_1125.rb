# (lo..hi).sum は両端が Integer なら Bignum でも等差数列の公式で一瞬（以前は全要素を作って止まらなかった。11/25）
def t(l) = (begin; r = yield; p [l, r.respond_to?(:size) && !r.is_a?(Integer) ? r.size : r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
mx = 2**63 - 1
h = 2**62
t(:sum1) { (1..2**62).sum }
t(:sum2) { (1...2**63).sum }
t(:sum3) { (1..mx).sum }
t(:sum4) { (1...mx).sum }
t(:sum5) { (-2**70..2**70).sum }
t(:sum6) { (-2**70...2**70).sum }
t(:sum7) { (2**64..2**64+3).sum }
t(:sum8) { (2**64..2**64).sum }
t(:sum9) { (2**64...2**64).sum }
t(:sum10) { (2**65..2**64).sum }
t(:sum11) { (1..10**30).sum(5) }
t(:sum12) { (1..10**30).sum(2**70) }
t(:sum14) { (1..10).sum }
t(:sum15) { (-5..5).sum }
t(:sum16) { (3..1).sum }
t(:sum17) { (10**20..10**20+1).sum { |x| x } }
t(:sum18) { (0..2**64).sum }
t(:sum19) { (1..2**62-1).sum }
t(:sum20) { (1..2**61).sum }
