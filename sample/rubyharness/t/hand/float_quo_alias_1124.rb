# Float#fdiv / quo（同じもの）は / を呼ぶ（CRuby の flo_quo = num_funcall1）ので alias / quo の後は NameError「1.0/2.0」・Complex / Bignum / Rational / BigDecimal / 0 の結果も CRuby と同じ（test_float の test_aliased_quo_recursion、rubyspec の quo is an alias of fdiv、11/24）
require "bigdecimal"
[[1.0, 2], [1.0, 2.0], [1.0, 3**80], [1.0, Rational(1, 3)], [1.0, Complex(1, 2)], [-1.0, Complex(0.0, -2)],
 [0.0, Complex(-1, 0)], [1.5, 0], [-1.5, 0], [0.0, 0], [1.0, BigDecimal("2")]].each do |x, y|
  a = begin; x.fdiv(y); rescue => e; e.class; end
  b = begin; x.quo(y); rescue => e; e.class; end
  p [a, b]
end
r = begin; 1.0.fdiv("x"); rescue => e; [e.class, e.message]; end
p r
r = begin; 1.0.fdiv(nil); rescue => e; [e.class, e.message]; end
p r
p Float.instance_method(:quo) == Float.instance_method(:fdiv)
p 1.0.quo(2), 1.0.quo(2.0), 3.0.quo(Rational(1,2)), (1.0.quo("x") rescue $!.class), 1.5.quo(0), (-1.0).quo(0.0)
class Float; $VERBOSE = nil; alias / quo; end
begin; p 1.0/2.0; rescue Exception => e; p e.class, e.message, e.name; end
p((2.0.quo(4.0) rescue [$!.class, $!.message]))
