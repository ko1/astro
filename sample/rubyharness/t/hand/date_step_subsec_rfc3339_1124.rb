# Date#step の向きは by <=> 0（nil は ArgumentError、0 は同じ日を出し続ける）・DateTime に Rational を足すとナノ秒より細かい端数も保つ（to_time.subsec）・offset の Numeric の子は to_r（Rational でなければ TypeError）・RFC3339 の t / 空白以外の区切りは deprecated の警告（呼び出し元の行）（test_date_arith / conv / parse、11/24）
require "date"
class Rat < Numeric; def to_r = self; end
d = DateTime.new(2002, 3, 14)
p((d.new_offset(Rat.new) rescue $!))
p((DateTime.new(2001,2,3,0,0,0,Rat.new) rescue $!))
pp = Date.new(2000, 1, 1); q = Date.new(1999, 12, 31)
o = Object.new; def o.<=>(*) = nil
p((pp.step(q, o).to_a rescue $!))
o = Object.new; def o.<=>(*) = 2
p((pp.step(q, o).to_a rescue $!))
o = Object.new; def o.<=>(*) = -1; def o.coerce(x) = [x, 1]
p((pp.step(q, o).first(2) rescue $!))
p((pp.step(q, 0).first(2) rescue $!))
x = DateTime.new(2004, 9, 19, 1, 2, 3, 0) + 456789123456789123.to_r/86400000000000000000000
t = x.to_time.utc; p [t.nsec, t.subsec]
x = DateTime.new(2004, 9, 19, 1, 2, 3, 0) + Rational(1, 3*86400)
p x.to_time.subsec, x.to_time.to_r
Warning[:deprecated] = true
$stderr = $stdout
p Date._rfc3339("2001-02-03\t04:05:06Z"), Date._rfc3339("2001-02-03 04:05:06Z"), DateTime.rfc3339("2001-02-03\n04:05:06Z")
p Date.new(2000, 1, 1).step(Date.new(1999, 12, 31), 0).lazy.first(3).size
