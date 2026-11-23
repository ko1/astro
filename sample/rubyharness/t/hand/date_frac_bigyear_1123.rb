# Date: 日の端数（日の中の時刻として保つ、年・月の端数は切り捨て）・Bignum の年（400 年の周期で畳む）・Date#infinite?（Float::INFINITY との Range）（test_date / test_switch_hitter、11/23）
require "date"
p Date.civil(2001, 2, 3.5), (Date.civil(2001, 2, Rational(7,2))), (Date.civil(2001.0, 2, 3)), (Date.civil(2001, 2.5, 3)), (Date.civil(2001.5, 2, 3))
p Date.civil(2001, 2, -1.5), Date.civil(2001, 2, 3.25), Date.jd(2451944.5), Date.jd(Rational('2451944.5')).jd, Date.jd(2451944.0).jd
p Date.ordinal(2001, 34.5), Date.commercial(2001, 5, 6.5), Date.civil(2001, 2, 3.5).day_fraction, Date.civil(2001, 2, 3.5) == Date.civil(2001,2,3)
p Date.civil(2001, 2, 3.5) + 1, (Date.civil(2001, 2, 3.5) - Date.civil(2001, 2, 3)), Date.civil(2001, 2, 3.5).to_s, Date.civil(2001,2,3.5).hash == Date.civil(2001,2,3).hash
d = Date.new(2020, 1, 1)
p (d <=> Float::INFINITY), (-Float::INFINITY <=> d), (Float::INFINITY <=> d)
o = Object.new; def o.infinite? = nil
p (Float::INFINITY <=> o), (1.0 <=> d)
p((Date.new(3171505571716611468830131104691, 2, 19) rescue $!))
p((d...Float::INFINITY).cover?(d + 1), ((-Float::INFINITY)...d).cover?(d - 1))
p Date.new(-3171505571716611468830131104691, 2, 19), Date.new(3171505571716611468830131104691,2,19) + 400, Date.new(-1_000_001, 3, 1).jd, Date.jd(5_000_000_000).to_s, Date.new(2_000_000, 12, 31).yday
