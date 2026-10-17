# Rational()/String#to_r: huge exponents (Float / "exponent is too large"), r suffix per operand, NaN/Infinity FloatDomainError (2026-10-18)
def t = (yield rescue $!)
p t { Rational(Float::NAN) }, t { Rational(Float::INFINITY) }, t { Rational(1, Float::NAN) }, t { Rational(-Float::INFINITY) }
p "3.0r/2.4R".to_r, "1r".to_r, "1.5r".to_r, "3/4r".to_r, "1e2r".to_r, "1r5".to_r
p t { Rational("1e-99999999999999999999") }, t { "1e-99999999999999999999".to_r }, t { Rational("1e99999999999999999999") }
p t { Rational("1e99999999999999999999", exception: false) }, t { Rational("1e9999999999", exception: false) }, t { Rational(Float::NAN, exception: false) }
p t { Rational("1/1e99999999999999999999") }, t { Rational("1e99999999999999999999/1") }, t{Rational("3r/4")}, t{Rational("1e2r")}, t{Rational(1.5, Float::NAN, exception: false)}
p t{Rational("1e-99999999999999999999", 2)}, t{"-1e-99999999999999999999".to_r}, t{"1e-9999999999".to_r}, t{"1/1e99999999999999999999".to_r}, t{"1e-99999999999999999999/1e-99999999999999999999".to_r}
p t{"-1e99999999999999999999".to_r}, t{Rational("1.5e3")}, t{Rational("-2.5/1.5e-2")}, t{"1_000e1_0".to_r}, t{Rational("1e200000")}.class, t{Rational("1e-99999999999999999999", nil)}
