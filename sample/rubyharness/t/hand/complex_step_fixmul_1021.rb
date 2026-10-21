# Fixnum + / * Complex is computed as Complex op Fixnum (fix_plus / fix_mul), keeping exact parts;
# a Complex step makes an ArithmeticSequence; a beginless one has no first.
p 1 * 1.0i, 1.0i * 1, 2 * Complex(0, 1.0), 1 + 1 * 1.0i, 0.0i + 1.0i, Complex(1, 2) * 2.0, 2.0 * Complex(1, 2)
p Complex(1, 2.0) * 3, 3 * Complex(1, 2.0), Complex(1,2) - 1.0, 1.5 + Complex(1,2), 1 + Complex(0, -0.0), 2 - Complex(1, 1.0)
p 2**70 * Complex(0, 1.0), 0 * Complex(1.0, 2.0), Complex(1.0, 2.0) * 0, 1 / Complex(0, 1.0), 3 * Complex(Float::INFINITY, 0)
s = (1..).step(1i); p s.take(3), (1..).step(1.0i).take(3), (0.0..).step(1.0i).take(3), (0.0i..).step(1.0i).take(3)
p s.class, s.first, s.first(2), s.size
seq = (..10).step(2)
p seq.first, ((seq.first(1) rescue $!)), (((..10.0).step(2.0).first(2) rescue $!)), seq.first(0)
