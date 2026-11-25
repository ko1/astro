# Regexp.new(timeout:) / Regexp.timeout= は CRuby と同じ uint64 ナノ秒で持つ: 上限は (2**64-1)/1e9、NaN は ArgumentError、1 ns 未満は none（test_regexp の test_timeout_corner_cases、11/25）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
t(1) { Regexp.new("foo", timeout: Float::INFINITY).timeout }
t(2) { Regexp.new("foo", timeout: 1e300).timeout }
t(3) { Regexp.new("foo", timeout: Float::NAN) }
t(4) { Regexp.new("foo", timeout: 0) }
t(5) { Regexp.new("foo", timeout: -1) }
t(6) { Regexp.new("foo", timeout: 1.5).timeout }
t(7) { Regexp.new("foo", timeout: 2).timeout }
t(8) { Regexp.new("foo", timeout: 1e10).timeout }
t(9) { Regexp.new("foo", timeout: 18446744073.709553).timeout }
t(10) { Regexp.new("foo", timeout: 18446744074).timeout }
t(11) { Regexp.new("foo", timeout: Rational(1, 3)).timeout }
t(12) { Regexp.new("foo", timeout: 1e-10).timeout }
t(13) { Regexp.new("foo", timeout: 1e-9).timeout }
t(14) { (Regexp.timeout = Float::INFINITY; Regexp.timeout) }
t(15) { (Regexp.timeout = 1e300; Regexp.timeout) }
t(16) { (Regexp.timeout = nil; Regexp.timeout) }
t(17) { (Regexp.timeout = 0.5; Regexp.timeout) }
t(18) { (Regexp.timeout = 2**70; Regexp.timeout) }
Regexp.timeout = nil
t(19) { Regexp.new("foo", timeout: 2**70).timeout }
t(20) { Regexp.new("foo", timeout: 1e19).timeout }
Regexp.timeout = nil
