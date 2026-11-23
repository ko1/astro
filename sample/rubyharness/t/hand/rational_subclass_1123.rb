# Rational の子クラス: convert・演算・abs / -@ / **・Marshal で保つ（test_ratsub）。結果の型の側の値のクラス（1 - r も）
class RationalSub < Rational; end
c = RationalSub.__send__(:convert, 1)
p c, c.class
p (c + 1).class, (c - 1).class, (c * 2).class, (c / 2).class, c.quo(2).class, (c ** 2).class, (-c).class, c.abs.class
p (1 + c).class, (Rational(1) + c).class, (c + 1.0).class, (c + c).class
c2 = c - 1
p (c - c2).class
p RationalSub.__send__(:convert, 1, 2).class
c5 = Marshal.load(Marshal.dump(c))
p c5 == c, c5.class
p c.hash == Rational(1).hash, [c.eql?(Rational(1)), Rational(1).eql?(c)]
c = RationalSub.send(:convert, 3); p (1 - c).class, (1 / c).class, (2 * c).class, (c ** 0).class, (c ** -1).class, c.round.class, c.to_r.class, c.rationalize.class, (c % 2).class, c.divmod(2).map(&:class), c.fdiv(2).class, (1.0 + c).class
class CS < Complex; end; z = CS.send(:convert, 1); p (1 - z).class, (2.0 + z).class, (c + z).class, (z - c).class
class NA < Numeric; def ==(o) = true; end; class NB < Numeric; def ==(o) = true; end
p NA.new.eql?(NB.new), NA.new.eql?(1), 1.eql?(1), 1.eql?(1.0), Rational(1).eql?(1), (2**70).eql?(2**70), 1.0.eql?(1.0)
