# 成分が利用者の Numeric（SimpleRat）の Complex: == は成分の #== で（a == b の C の経路も）、** は成分を #to_f で Float に・Rational#== は組み込みの数以外なら other == self（Complex 含む）（test_complexrational、11/24）
def SimpleRat(*a) SimpleRat.new(*a) end

class SimpleRat < Numeric

  def initialize(num, den = 1)
    if den == 0
      raise ZeroDivisionError, "divided by zero"
    end
    if den < 0
      num = -num
      den = -den
    end
    gcd = num.gcd(den)
    @num = num.div(gcd)
    @den = den.div(gcd)
  end

  def numerator() @num end
  def denominator() @den end

  def +@() self end
  def -@() self.class.new(-@num, @den) end

  def +(o)
    case o
    when SimpleRat, Rational
      a = @num * o.denominator
      b = o.numerator * @den
      self.class.new(a + b, @den * o.denominator)
    when Integer
      self + self.class.new(o)
    when Float
      to_f + o
    else
      x, y = o.coerce(self)
      x + y
    end
  end

  def -(o)
    case o
    when SimpleRat, Rational
      a = @num * o.denominator
      b = o.numerator * @den
      self.class.new(a - b, @den * o.denominator)
    when Integer
      self - self.class.new(o)
    when Float
      to_f - o
    else
      x, y = o.coerce(self)
      x - y
    end
  end

  def *(o)
    case o
    when SimpleRat, Rational
      a = @num * o.numerator
      b = @den * o.denominator
      self.class.new(a, b)
    when Integer
      self * self.class.new(o)
    when Float
      to_f * o
    else
      x, y = o.coerce(self)
      x * y
    end
  end

  def quo(o)
    case o
    when SimpleRat, Rational
      a = @num * o.denominator
      b = @den * o.numerator
      self.class.new(a, b)
    when Integer
      if o == 0
        raise ZeroDivisionError, "divided by zero"
      end
      self.quo(self.class.new(o))
    when Float
      to_f.quo(o)
    else
      x, y = o.coerce(self)
      x.quo(y)
    end
  end

  alias / quo

  def floor
    @num.div(@den)
  end

  def ceil
    -((-@num).div(@den))
  end

  def truncate
    if @num < 0
      return -((-@num).div(@den))
    end
    @num.div(@den)
  end

  alias to_i truncate

  def round
    if @num < 0
      num = -@num
      num = num * 2 + @den
      den = @den * 2
      -(num.div(den))
    else
      num = @num * 2 + @den
      den = @den * 2
      num.div(den)
    end
  end

  def div(o) (self / o).floor end
  def quot(o) (self / o).truncate end

  def modulo(o)
    q = div(o)
    self - o * q
  end

  def remainder(o)
    q = quot(o)
    self - o * q
  end

  alias % modulo

  def divmod(o) [div(o), modulo(o)] end
  def quotrem(o) [quot(o), remainder(o)] end

  def **(o)
    case o
    when SimpleRat, Rational
      Float(self) ** o
    when Integer
      if o > 0
	a = @num ** o
	b = @den ** o
      elsif o < 0
	a = @den ** -o
	b = @num ** -o
      else
	a = b = 1
      end
      self.class.new(a, b)
    when Float
      to_f ** o
    else
      x, y = o.coerce(self)
      x ** y
    end
  end

  def <=>(o)
    case o
    when SimpleRat, Rational
      a = @num * o.denominator
      b = o.numerator * @den
      return a <=> b
    when Integer
      self <=> self.class.new(o)
    when Float
      to_f <=> o
    else
      x, y = o.coerce(self)
      x <=> y
    end
  end

  def ==(o)
    begin
      (self <=> o) == 0
    rescue
      false
    end
  end

  def coerce(o)
    case o
    when Rational
      [self.class.new(o.numerator, o.denominator), self]
    when Integer
      [self.class.new(o), self]
    when Float
      [o, self.to_f]
    else
      super
    end
  end

  def hash() @num.hash ^ @den.hash end

  def to_f() @num.to_f / @den.to_f end
  def to_r() self end
  def to_s() format('%s/%s', @num, @den) end

  def inspect() format('#SR(%s)', to_s) end

  def marshal_dump() [@num, @den] end
  def marshal_load(a) @num, @den = a end

end
c = Complex(SimpleRat(2,3),SimpleRat(1,2))
cc = Complex(Rational(3,2),Rational(2,1))
[[:+@], [:-@], [:+, 2], [:-, 2], [:*, 2], [:/, 2], [:**, 2], [:+, 2.0], [:+, cc], [:-, cc], [:*, cc], [:/, cc], [:**, cc], [:quo, 2], [:fdiv, 2]].each do |m, *a|
  r = (c.__send__(m, *a) rescue $!)
  p [m, a, r, (r.real.class rescue nil), (r.imaginary.class rescue nil)]
end
p Complex(SimpleRat(2,3),SimpleRat(1,2)) == +c, (2 + c), (2 * c), (cc + c), (2.0 - c)
p [1, Rational(1,2)].include?(Complex(Rational(1,2), 0)), {Rational(1,2) => 1}.key?(Complex(Rational(1,2), 0))
class N < Numeric; def ==(o) = true; end
p Rational(2,3).send(:==, N.new), Rational(2,3).send(:==, Object.new), Rational(1,1).send(:==, 1), Rational(1,2).send(:==, Complex(Rational(1,2),0)), Rational(1,2) == Complex(Rational(1,2),1), Rational(1,2) == Complex(0.5, 0)
p Complex(SimpleRat(2,3),SimpleRat(3,2)) == Complex(Rational(2,3),Rational(3,2)), Complex(Rational(2,3),Rational(3,2)) == Complex(SimpleRat(2,3),SimpleRat(3,2)), Complex(Rational(2,3),Rational(3,2)) != Complex(SimpleRat(2,3),SimpleRat(3,2))
