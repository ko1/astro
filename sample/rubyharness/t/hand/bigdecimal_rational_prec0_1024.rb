# BigDecimal(rational, 0) is the numerator #div the denominator at precision 0 (bigdecimal 4: the `/` digits); only an
# OMITTED precision is the ArgumentError (ActiveSupport's number_to_rounded does `rational.to_d(0)`)
require "bigdecimal"
require "bigdecimal/util"
[[Rational(1, 3), 0], [Rational(1, 3)], [Rational(1, 4), 0], [Rational(-22, 7), 0], [Rational(1, 3), 5],
 [Rational(10**40 + 1, 3), 0], [Rational(1, 3), -1]].each { |a| p((BigDecimal(*a) rescue [$!.class, $!.message])) }
p BigDecimal(Rational(1, 3), exception: false), Rational(1, 3).to_d, Rational(2, 3).to_d(3)
