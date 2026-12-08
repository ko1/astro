# --build: node_lit_obj literals (Bignum, Rational, Complex, big Float, -0.0) next to a flonum (node_lit).
# The pinned-space form once baked their SD pools before korb_lit_fill: all but 2.0 came out nil.
def big = 123456789012345678901234567890
def nbig = -0xffff_ffff_ffff_ffff_ffff
def flt = 2.0
def huge = 1.0e300
def nzero = -0.0
def rat = 3r
def bigrat = 12345678901234567890.123456789r
def cpx = 2i
def cpx2 = 1.5i
def cpx3 = 2ri
%i[big nbig flt huge nzero rat bigrat cpx cpx2 cpx3].each do |m|
  a = send(m)
  GC.start
  b = send(m)
  p [m, a, a.class, a == b, a.equal?(b)]
end
p 1.0 / nzero
x = 0
200.times { x += big + flt.to_i + rat.numerator + cpx.imaginary }
p x
p 100000000000000000000000000001 * 100000000000000000000000000002, 1.0e300 * 2.5, 7r / 3 + 1.25r
