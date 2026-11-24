# date（新しい master）: Date の小数の日（コンストラクタ・+ / -・next_day / prev_day / step）は「Date with fractional day is deprecated」、zone の小数の時（+00.5）は「decimal hour in a zone offset is deprecated」（Warning[:deprecated] の時）。Date <=> Numeric は -1 / 0 / 1（11/24）
require "date"
Warning[:deprecated] = true
def w
  out = []
  Warning.singleton_class.alias_method(:__ow, :warn) unless Warning.respond_to?(:__ow)
  Warning.define_singleton_method(:warn) { |m, **| out << m[/(fractional day|decimal hour)/] }
  r = yield
  [out.compact, r]
ensure
  Warning.singleton_class.alias_method(:warn, :__ow)
end
d = Date.new(2001, 2, 3)
dt = DateTime.new(2001, 2, 3)
cases = {
  "new 3.5" => -> { Date.new(2001, 2, 3.5) }, "civil r" => -> { Date.civil(2001, 2, Rational(7, 2)) },
  "jd f" => -> { Date.jd(2451944.5) }, "ordinal" => -> { Date.ordinal(2001, 34.5) },
  "commercial" => -> { Date.commercial(2001, 5, Rational(3, 2)) }, "d+0.5" => -> { d + 0.5 },
  "d+r" => -> { d + Rational(1, 2) }, "d-0.5" => -> { d - 0.5 }, "d-r" => -> { d - Rational(1, 2) },
  "next_day" => -> { d.next_day(0.5) }, "prev_day" => -> { d.prev_day(Rational(1, 2)) },
  "step" => -> { d.step(d + 1, 0.5).to_a.size }, "new 3.0" => -> { Date.new(2001, 2, 3.0) },
  "jd r" => -> { Date.jd(Rational(2451944)) }, "d+1" => -> { d + 1 }, "d+1.0" => -> { d + 1.0 },
  "d+r2" => -> { d + Rational(2, 1) }, "d-1.0" => -> { d - 1.0 }, "d>>1" => -> { d >> 1 },
  "d<<1" => -> { d << 1 }, "next_day 2" => -> { d.next_day(2) }, "DT new" => -> { DateTime.new(2001, 2, 3.5) },
  "DT jd" => -> { DateTime.jd(2451944.5) }, "dt+0.5" => -> { dt + 0.5 }, "dt-r" => -> { dt - Rational(1, 2) },
  "parse .123" => -> { Date._parse("2001-02-03T00:00:00+00.123")[:offset] },
  "parse 23:59:59" => -> { Date._parse("2001-02-03T00:00:00+23:59:59")[:offset] },
  "strptime .5" => -> { Date._strptime("+00.5", "%z")[:offset] },
  "strptime 0530" => -> { Date._strptime("+0530", "%z")[:offset] },
  "DT new off .5" => -> { DateTime.new(2001, 2, 3, 0, 0, 0, "+00.5").offset },
  "new_offset .5" => -> { dt.new_offset("+09.5").offset },
  "parse z" => -> { Date._parse("10:00 +05.25")[:offset] },
}
cases.each { |k, pr| p [k, w(&pr)[0]] }
n = Class.new(Numeric) { def coerce(x) = [self, x]; def <=>(x) = 5 }.new
p Date.new(2000, 1, 1) <=> n
