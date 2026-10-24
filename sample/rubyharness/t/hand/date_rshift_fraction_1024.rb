# Date#>> / #<< with a non-Integer count of months: the month index is y*12 + m-1 + n, and the fraction is dropped
# (ActiveSupport's Duration "P1Y0.5M" advances a Time by 0.5 months; koruby built month 1.5 and raised "invalid date")
require "date"
d = Date.new(2026, 10, 24)
p d >> 6.0, d >> 0.5, d >> Rational(3, 2), d >> 1.5, Date.new(2026, 1, 31) >> 0.5, d << 0.5, d << 1.5, d >> -13.25
p Date.new(2024, 1, 31) >> 1, Date.new(2024, 3, 31) << 1, d >> 12, (d >> "1" rescue [$!.class, $!.message])
p DateTime.new(2026, 1, 31, 10, 20) >> 1.5
