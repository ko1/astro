# bigdecimal 4.1.3: Float との比較は最短の 10 進表現を 16 桁で切る（rb_float_convert_to_BigDecimal）・BigDecimal#precision_scale（11/24）
require "bigdecimal"
p BigDecimal("8.03") <=> 8.03, BigDecimal("0.84551240822557006") <=> 0.84551240822557006, BigDecimal("1.2345678901234567") <=> 1.2345678901234567
p BigDecimal("8.03") == 8.03, BigDecimal("1.2345678901234567") == 1.2345678901234567, BigDecimal("0.1") < 0.2, BigDecimal("1") + 0.1
p BigDecimal("1").coerce(0.84551240822557006).map(&:to_s), (BigDecimal("2") * 1.2345678901234567).to_s
p %w[31.0344830 1.2300 0.0100 0.000123400 100.00 1E20 1E-20 0.000].map { BigDecimal(_1).precision_scale }
