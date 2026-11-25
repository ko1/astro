# 巨大な Integer の範囲の min(n) / max(n) { cmp }: CRuby の nmin_i / nmin_filter の移植（比較の順と同点の生き残り、11/25 の監査 119 の 3 件）
def t(l) = (begin; r = yield; p(r); rescue Exception => e; p [l, e.class, e.message]; end)
t(1) { (1..2**40).min(2) { |a, b| break [a, b] } }
t(2) { (1..2**40).max(2) { |a, b| break [a, b] } }
t(3) { (1..2**40).min(0) { |a, b| break 7 } }
t(4) { (1..2**40).min(-1) { |a, b| break 7 } }
t(5) { (1..2**40).min(3) { |a, b| break [a, b] } }
t(6) { (1..2**40).max(1) { |a, b| break [a, b] } }
R = (1..2**20 + 2)
[1, 3, 7].each do |n|
  [3, 10].each do |m|
    t([:min, n, m]) { R.min(n) { |a, b| (a % m) <=> (b % m) } }
    t([:max, n, m]) { R.max(n) { |a, b| (a % m) <=> (b % m) } }
  end
  t([:min_desc, n]) { R.min(n) { |a, b| b <=> a } }
  t([:max_desc, n]) { R.max(n) { |a, b| b <=> a } }
end
t(:flo) { R.min(3) { |a, b| (a - b).to_f } }
t(:nil) { R.min(2) { |a, b| nil } }
t(:nil_max) { R.max(2) { |a, b| a > 5 ? nil : 0 } }
t(:neg) { (-2**20 - 5..5).min(4) { |a, b| a.abs <=> b.abs } }
t(:excl) { (1...2**20 + 3).max(2) { |a, b| a <=> b } }
t(:small) { (1..10).min(3) { |a, b| b <=> a } }
t(:endless) { (1..).min(2) { |a, b| a <=> b } }
