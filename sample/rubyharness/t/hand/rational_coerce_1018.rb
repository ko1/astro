# Rational(a, b) operand #to_int / #to_r pass, coerced operand for % / divmod, pre-1.9.3 Marshal form of Rational/Complex (2026-10-18)
def t = (yield rescue $!)
class ObjectX
  def +(x) Rational(1) end
  alias - +
  alias * +
  alias / +
  alias quo +
  alias div +
  alias % +
  alias remainder +
  alias ** +
  alias <=> +
  def coerce(x) [x, Rational(1)] end
end
x = ObjectX.new
%w(+ - * / quo div % remainder ** divmod modulo fdiv <=> == <).each { |op| p [op, t { Rational(1).__send__(op, x) }] }
o = Object.new; def o.to_int; 1; end
p t { Rational(o, 1) }, t { Rational(1, o) }, t { Rational(o, o) }, t { Rational(o) }
r = Object.new; def r.to_r = 3r
p t { Rational(r, 2) }, t { Rational(2, r) }, t { Rational(r) }
b = Object.new; def b.to_r = 3
p t { Rational(b, 2) }, t { Rational(Object.new, 2) }, t { Rational(1, Object.new) }, t { Rational(Object.new, 2, exception: false) }
p t { Marshal.load("\x04\x08o:\x0dRational\x07:\x11@denominatori\x07:\x0f@numeratori\x06") }
p t { Marshal.load("\x04\x08o:\x0cComplex\x07:\x0a@reali\x07:\x0b@imagei\x06") }
