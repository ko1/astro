# Rational against NaN (ordering raises, <=> is nil, == is false), a real Complex as the other side, Complex.polar on the axes.
t = ->(&b) { begin; b.call.inspect; rescue => e; "#{e.class}: #{e.message}"; end }
N = Float::NAN
puts t.() { Rational(1, 3) < N }, t.() { Rational(1, 3) >= N }, t.() { N < Rational(1, 2) }, t.() { N <=> Rational(1, 2) }, t.() { N == Rational(1, 2) }
puts t.() { Rational(1, 3) <=> N }, t.() { Rational(1, 3) == N }, t.() { Rational(1, 3).eql?(N) }, t.() { Rational(1, 2).between?(0, N) }
puts t.() { 1 < N }, t.() { 2**70 < N }, t.() { Rational(1, 2) < "x" }, t.() { Rational(1, 2) < nil }, t.() { Rational(1, 2) <=> nil }
puts t.() { Rational(1, 2) < Complex(1, 0) }, t.() { Rational(1, 2) < Float::INFINITY }, t.() { Rational(1, 2) > -Float::INFINITY }
p Rational(1, 3) < 0.5, Rational(1, 3) == 1/3r, Rational(1, 2) == 0.5, Rational(1, 2) <=> 0.25
pi = Math::PI
[[1, pi / 2], [2.5, pi], [3, pi / 2 + pi], [Rational(1, 2), pi], [0, 1.0], [1, 0], [2, pi / 4], [1, 1], [2**70, pi], [-3, pi / 2], [1.0, pi / 2],
 [1, Rational(1, 2)], [0.0, pi]].each { |m, a| p Complex.polar(m, a) }
p Complex.polar(1), Complex.polar(Complex(2, 0), pi / 2), Complex(0, 1) ** 2, Complex.polar(1, pi).real.class
