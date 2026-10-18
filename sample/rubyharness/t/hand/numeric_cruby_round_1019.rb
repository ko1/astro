# Rational#to_f / Integer#fdiv round as CRuby's rb_int_fdiv_double (not always to nearest)
srand(7)
mism = 0
1000.times do
  n = rand(2**200) - 2**199
  d = rand(2**120) + 1
  x = Rational(n, d).to_f
  mism += 1 if x != n.fdiv(d)
end
p mism
p Rational(3, 0x20_0000_0000_0001).to_f
p Rational(0xa42fcabf_c51ce400_00001000_00000000_00000000_00000000_00000000_00000000, 1 << 1074).to_f
p (10**400).fdiv(3), 1.fdiv(10**323), (2**64 + 1).fdiv(2**53 + 1)
p 7.fdiv(0), -(10**30).fdiv(0)

# Float <=> a Fixnum beyond 2**53
bad = (53..62).select { |i| int = 1 << i; flt = int.to_f; (flt <=> int + 1) != -1 || (flt <=> int - 1) != 1 }
p bad

# floor/ceil with ndigits
p 1.1.floor(1), 1.15.ceil(1), -1.15.floor(1), 12.34.floor(16), 0.1.ceil(1), Float::MIN.ceil(1)
p 1e-24.ceil(24), 123456.789.floor(-2), 1.0e300.floor(5)

# Float() details
p Float(([1] * 400).join("_")), Float("1_0." + "1" * 70 + "e1_0")
o = Object.new; def o.to_f; raise "x"; end
p Float(o, exception: false), $!
p (Float("0".encode("utf-16le")) rescue $!.class), (Integer("0".encode("utf-16le"), exception: false) rescue $!.class)
p (1.0.round(half: "up".encode("utf-16be")) rescue $!.class)

# Integer
p (Integer(Object.new, 1) rescue $!.class)
p 1[...0], 4[...2], (3[..0] rescue $!.class), (3[...1] rescue $!.class), (-1)[...0]
oc = Object.new; def oc.coerce(other); [other, 10]; end
p 1234.ceildiv(oc)

# Complex
c = Complex(1, 0)
p Complex(c).equal?(c), (Complex(c, bad_keyword: true) rescue $!.class)
p Complex(1, 2).fdiv(Complex(2, 3)), Complex(1, 2).fdiv(2)
p (1 <=> Complex(1)), (1 <=> Complex(1, 1)), (1.0 <=> Complex(2)), (2r <=> Complex(1)), (2**70 <=> Complex(1))
k = Class.new(Numeric)
num = 0
k.define_method(:==) { num == it }
p Complex(3, k.new).to_r
num = 1
p (Complex(3, k.new).to_r rescue $!.class)
k.define_method(:to_r) { 0r }
p Complex(3, k.new).to_r
oe = Object.new; def oe.to_c; raise "y"; end
p Complex(oe, exception: false)
