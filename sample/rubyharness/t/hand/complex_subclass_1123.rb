# Complex の子クラス: convert と + - * / が子クラスを返す（test_complex の test_compsub）
class ComplexSub < Complex; end
c = ComplexSub.__send__(:convert, 1)
p c, c.class, c.is_a?(Numeric)
p (c + 1).class, (c - 1).class, (c * 2).class, (c / 2).class, c.quo(2).class
c2 = c - 1
p (c - c2).class, (c - c2)
p (Complex(1) + c).class
p ComplexSub.__send__(:convert, 1, 2).class
p ComplexSub.__send__(:convert, 1, 2)
p c == Complex(1), c.hash == Complex(1).hash, [c.eql?(Complex(1)), Complex(1).eql?(c)]
c5 = Marshal.load(Marshal.dump(c))
p c5 == c, c5.class
p Complex.__send__(:convert, 3).class
p (Complex(1, 2) + 1).class
