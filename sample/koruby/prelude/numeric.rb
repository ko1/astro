module Comparable
  # clamp's cold argument shapes (builtins/float.c korb_clamp_slow): arity, duck-typed range, TypeError
  def __clamp_slow(*args)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" unless args.size == 1 || args.size == 2
    return clamp(*args) if args.size == 2
    arg = args[0]
    if arg.is_a?(Range)
      min, max, excl = arg.begin, arg.end, arg.exclude_end?
    elsif !arg.is_a?(Enumerator::ArithmeticSequence) && arg.respond_to?(:begin) && arg.respond_to?(:end) && arg.respond_to?(:exclude_end?)   # rb_range_values: an ArithmeticSequence is no Range
      min, max, excl = arg.begin, arg.end, !!arg.exclude_end?
    else
      name = arg.nil? || arg.equal?(true) || arg.equal?(false) ? arg.inspect : arg.class
      raise TypeError, "wrong argument type #{name} (expected Range)"
    end
    raise ArgumentError, "cannot clamp with an exclusive range" if excl && !max.nil?
    clamp(min, max)
  end
end

# Numeric — generic #coerce for custom Numeric subclasses.  Integer/Float/Rational
# have their own (C) #coerce; this is the fallback now that Numeric is a real class.
class Numeric
  # CRuby num_funcall0 / num_funcall1: rb_exec_recursive(_paired) around the call, so a user Numeric whose
  # operators call each other ends in a NameError ("R.zero?" / "-R" / "R-R"), not a SystemStackError.
  # CRuby keeps one list per running method (rb_frame_last_func), so `from` names the Numeric method that
  # makes the call: #divmod's #div does not see #div's own marks.
  def self.__rec_list(kind, from)
    tbls = (Thread.__current[:__num_rec] ||= {})
    tbls[[kind, from]] ||= {}.compare_by_identity
  end
  def self.__rec0(x, func, from)
    tbl = __rec_list(0, from)
    if tbl.key?(x)
      nm = func.to_s
      msg = if nm.match?(/\A[A-Za-z0-9]/) then "#{x}.#{nm}"
            elsif nm.size == 2 && nm[1] == "@" then "#{nm[0]}#{x}"
            else "#{nm}#{x}" end
      raise NameError.new(msg, func)
    end
    tbl[x] = true
    begin
      x.__send__(func)
    ensure
      tbl.delete(x)
    end
  end
  def self.__rec1(x, func, y, from)
    tbl = __rec_list(1, from)
    inner = (tbl[y] ||= {}.compare_by_identity)
    if inner.key?(x)
      nm = func.to_s
      msg = nm.match?(/\A[A-Za-z0-9]/) ? "#{x}.#{nm}(#{y})" : "#{x}#{nm}#{y}"
      raise NameError.new(msg, func)
    end
    inner[x] = true
    begin
      x.__send__(func, y)
    ensure
      inner.delete(x)
      tbl.delete(y) if inner.empty?
    end
  end
  def self.__rec_bit(x, func, y)   # num_funcall_bit_1, run from Integer#&|^ (so `func` names the list too)
    tbl = __rec_list(2, func)
    inner = (tbl[y] ||= {}.compare_by_identity)
    raise NameError.new("#{x}#{func}#{y}", func) if inner.key?(x)
    inner[x] = true
    begin
      x.__send__(func, y)
    ensure
      inner.delete(x)
      tbl.delete(y) if inner.empty?
    end
  end
  def coerce(other)
    return [other, self] if other.instance_of?(self.class)
    x = Float(self)   # num_coerce: rb_Float(x) of the receiver first, then of the argument
    [Float(other), x]
  end
  # Generic fallbacks for Numeric subclasses (Integer/Float/Rational/Complex have
  # their own C implementations, which take precedence).
  def i = Complex.__send__(:__new_raw, 0, self)                # Numeric#i (Rational and user Numerics; Integer/Float have C ones)
  def abs; self < 0 ? Numeric.__rec0(self, :-@, :abs) : self; end
  alias magnitude abs                     # CRuby: #magnitude is an alias of #abs (same UnboundMethod)
  # CRuby Numeric#-@: 0 - self via #coerce (subtract 2nd from 1st).
  def -@
    r = coerce(0)
    raise TypeError, "coerce must return [x, y]" unless r.is_a?(Array) && r.size == 2
    Numeric.__rec1(r[0], :-, r[1], :-@)
  end
  def abs2; self * self; end
  # angle: 0 for non-negative reals, PI for negative (Float/Integer have their own)
  def arg; self < 0 ? Math::PI : 0; end
  alias angle arg
  alias phase arg
  def to_c = Complex(self, 0)             # Numeric#to_c (a user Numeric; the builtins have their own)
  def rectangular; [self, 0]; end         # a real's rectangular form (Complex overrides)
  alias rect rectangular
  def polar; [self.abs, self.arg]; end
  def conjugate; self; end
  alias conj conjugate
  def real?; true; end                    # Complex overrides
  def zero?; self == 0; end
  def nonzero?; Numeric.__rec0(self, :zero?, :nonzero?) ? nil : self; end
  def negative?; self < 0; end
  def positive?; self > 0; end
  def integer?; false; end
  def numerator; self.to_r.numerator; end       # CRuby: delegates to the Rational form
  def denominator; self.to_r.denominator; end
  def to_int; Numeric.__rec0(self, :to_i, :to_int); end   # a missing #to_i is a NoMethodError (a bare to_i would be a NameError)
  def div(other)
    raise ZeroDivisionError, "divided by 0" if 0 == other   # CRuby num_div checks before dispatching #/
    Numeric.__rec1(self, :/, other, :div).floor
  end
  def %(other); self - other * Numeric.__rec1(self, :div, other, :%); end
  alias modulo %                          # CRuby: #modulo is an alias of #%
  # CRuby num_divmod is [num_div, num_modulo]; #/ is therefore dispatched twice.
  # CRuby's num_divmod is rb_assoc_new(num_div(x, y), num_modulo(x, y)) and gcc evaluates the modulo first:
  # num_modulo is `x - y * x.div(y)` (the subclass's own #% is never called)
  def divmod(other)
    m = self - other * Numeric.__rec1(self, :div, other, :divmod)
    raise ZeroDivisionError, "divided by 0" if 0 == other   # num_div, called straight from C: its #/ runs in #divmod's own frame
    [Numeric.__rec1(self, :/, other, :divmod).floor, m]
  end
  # A Numeric has no identity of its own, so CRuby refuses singleton methods on
  # one (Integer/Float already raise from the C side).
  def singleton_method_added(name)
    raise TypeError, "can't define singleton method \"#{name}\" for #{self.class}"
  end
  def dup; self; end                      # a Numeric is its own copy
  def clone(freeze: nil)
    raise ArgumentError, "unexpected value for freeze: #{freeze.class}" unless freeze.nil? || freeze == true || freeze == false
    raise ArgumentError, "can't unfreeze #{self.class}" if freeze == false
    self
  end
  # CRuby num_eql: values of different builtin types (TYPE: a subclass keeps its base's; user Numerics are all
  # T_OBJECT) are never eql?; the same type defers to #==
  def eql?(other)
    return false unless other.is_a?(Numeric) && __num_type == other.__send__(:__num_type)
    (self == other) ? true : false
  end
  private def __num_type
    case self
    when Integer then Integer
    when Float then Float
    when Rational then Rational
    when Complex then Complex
    else Object
    end
  end
  # CRuby's num_remainder: a non-Numeric argument is coerced first, then the
  # sign test is two explicit comparisons per side, in this order (a Numeric
  # subclass may define only the operators CRuby actually uses).
  def remainder(other)
    a, b = self, other
    unless other.is_a?(Numeric)   # do_coerce(err = TRUE): no #coerce -> "X can't be coerced into Integer"; a non-pair result -> "coerce must return [x, y]"
      pr = begin
        other.__send__(:coerce, self)   # rb_check_funcall: also reaches a #method_missing; a NoMethodError for :coerce itself means "none"
      rescue NoMethodError => e
        raise unless e.name == :coerce && e.receiver.equal?(other)
        nm = (other.nil? || other == true || other == false) ? other.inspect : other.class
        raise TypeError, "#{nm} can't be coerced into #{self.class}"
      end
      raise TypeError, "coerce must return [x, y]" unless pr.is_a?(Array) && pr.size == 2
      a, b = pr
    end
    z = Numeric.__rec1(a, :%, b, :remainder)
    cmp0 = ->(v, op) { v.respond_to?(op) ? v.__send__(op, 0) : raise(ArgumentError, "comparison of #{v.class} with 0 failed: unable to compare with zero") }   # rb_num_negative_int_p
    if z != 0 && ((cmp0.(a, :<) && cmp0.(b, :>)) || (cmp0.(a, :>) && cmp0.(b, :<)))
      return a if b.is_a?(Float) && b.infinite?
      z - b
    else
      z
    end
  end
  alias __num_remainder remainder   # Integer#remainder(a coercible object) goes here
  private :__num_remainder
  def fdiv(other); Float(self) / other; end   # num_fdiv: rb_Float(x) / y (no #to_f is a TypeError)
  # CRuby num_quo converts through rb_convert_type, so a #to_r that returns a
  # non-Rational is a TypeError rather than silently going on.
  def quo(other)
    return fdiv(other) if other.is_a?(Float)
    raise TypeError, "can't convert #{self.class} into Rational" unless respond_to?(:to_r)
    r = self.to_r
    unless r.is_a?(Rational)
      raise TypeError, "can't convert #{self.class} into Rational " \
                       "(#{self.class}#to_r gives #{r.class})"
    end
    r.quo(other)
  end
  # Rounding fallbacks: CRuby's Numeric converts to Float and delegates.
  def floor(ndigits = 0); Float(self).floor(ndigits); end   # rb_Float: no #to_f is a TypeError, not a NoMethodError
  def ceil(ndigits = 0); Float(self).ceil(ndigits); end
  def round(ndigits = 0, **kw); Float(self).round(ndigits, **kw); end   # num_round: flo_round(argc, argv, rb_Float(num)), half: included
  def truncate(ndigits = 0); Float(self).truncate(ndigits); end
  # Complex-number protocol for a real Numeric (Complex overrides these).
  def real; self; end
  def imaginary; 0; end
  alias imag imaginary
  def finite?; true; end        # Float's C impl overrides for NaN/Infinity
  def infinite?; nil; end       # Float's C impl overrides
  def +@; self; end             # unary plus is identity for every Numeric
  # Numeric#step fallback (Integer/Float have C impls that take precedence).
  # Supports positional (limit, step) and keyword (by:, to:) forms; without a
  # block returns an Enumerator.
  # A non-Numeric limit or step: CRuby's num_step makes a plain sized Enumerator,
  # and iterating or sizing it asks the operands themselves (num_step_scan_args,
  # ruby_num_interval_step_size), so the errors are theirs.
  private def __step_bad_enum(limit, st)
    to_enum(:step, limit, st) { __step_generic_size(limit, st) }
  end
  private def __step_negative?(st)   # num_step_negative_p
    return st < 0 if st.is_a?(Integer)
    raise TypeError, "0 can't be coerced into #{st.class}" unless st.respond_to?(:>)   # coerce_failed(step, 0)
    !(st > 0)
  end
  private def __step_generic(limit, st)
    raise ArgumentError, "step can't be 0" if st == 0
    desc = __step_negative?(st)
    limit = desc ? -Float::INFINITY : Float::INFINITY if limit.nil?
    if is_a?(Float) || limit.is_a?(Float) || st.is_a?(Float)   # ruby_float_step: NUM2DBL each, then the Float loop (an endless step is a Float one too)
      Float(self).step(Float(limit), Float(st)) { |x| yield x }
      return self
    end
    cmp = desc ? :< : :>
    i = self
    until i.__send__(cmp, limit)
      yield i
      i += st
    end
    self
  end
  private def __step_generic_size(limit, st)
    desc = __step_negative?(st)
    limit = desc ? -Float::INFINITY : Float::INFINITY if limit.nil?
    return (Float(self); Float(limit); Float(st); nil) if is_a?(Float) || limit.is_a?(Float) || st.is_a?(Float)
    cmp = case st <=> 0
          when 0 then return Float::INFINITY
          when -1 then :<
          else :>
          end
    return 0 if __send__(cmp, limit)
    n = (limit - self).div(st)
    n + 1
  end

  # a block step with a Float and a Complex operand (korb_m_num_step's failure side): Complex -> Float (NUM2DBL), then the Float loop
  def __step_cplx_float(limit, st, &block)
    limit = limit.to_f if Complex === limit
    st = st.to_f if Complex === st
    step(limit, st, &block)
  end

  def step(limit = (no_lim = true; nil), step_by = (no_st = true; nil), by: nil, to: nil, &block)
    kw = !by.nil? || !to.nil?
    limit = to unless to.nil?
    st = !by.nil? ? by : (step_by.nil? ? 1 : step_by)
    unless block_given?                    # an ArithmeticSequence, as Integer / Float#step give
      return __step_bad_enum(limit, st) unless st.is_a?(Numeric)
      return __arith_seq(self, limit, kw ? st : step_by, kw || !no_st ? 2 : (no_lim ? 0 : 1))
    end
    raise ArgumentError, "step can't be 0" if st == 0
    __step_generic(limit, st, &block)
  end
end

# The C Float#arg/#polar answer 0 for NaN; CRuby propagates the NaN.  CRuby
# tests signbit(), so -0.0 is negative here too.
class Integer
  # n.upto(bad) / n.downto(bad) without a block: CRuby hands back the
  # Enumerator and only #size / #each raise the comparison error.
  def __iter_enum_bad(meth, lim)
    to_enum(meth, lim) { ::Kernel.__cmperr(self, lim, coercion: true) }
  end
  private :__iter_enum_bad
  # a long n.upto(m) / n.downto(m) without a block (builtins/array.c): streamed, not materialized
  def __iter_enum_gen(meth, lim)
    to_enum(meth, lim) do
      next ::Float::INFINITY if lim.is_a?(::Float) && lim.infinite?
      n = meth == :upto ? lim.floor - self + 1 : self - lim.ceil + 1
      n < 0 ? 0 : n
    end
  end
  private :__iter_enum_gen
end
class Float
  # flo_quo (fdiv and quo both) is num_funcall1(x, '/', y): it calls `/`, so after `alias / quo` the same pair
  # coming back is a NameError
  def fdiv(other)
    stk = (Thread.__current[:__flo_quo] ||= [])
    raise NameError.new("#{self}/#{other}", :/) if stk.any? { |x, y| x.eql?(self) && y.eql?(other) }
    stk.push([self, other])
    begin
      self / other
    ensure
      stk.pop
    end
  end
  alias quo fdiv
  def arg
    return self if nan?
    (self < 0 || (self == 0 && (1.0 / self) < 0)) ? Math::PI : 0
  end
  alias angle arg
  alias phase arg
  def polar; [abs, arg]; end
  # the C rationalize's slow path (eps not a plain real, NaN/Inf eps, or p/q past int64): CRuby's rational.c steps
  # float_rationalize: a negative self is rationalized as -self (so -Infinity raises "Infinity") and the numerator negated
  def __rationalize_prec(prec)   # rb_flt_rationalize_with_prec
    neg = self < 0.0
    flt = neg ? -self : self
    e = prec.abs
    a = flt - e
    b = flt + e
    rat = a == b ? flt.to_r : __rationalize_internal(a, b)
    neg ? -rat : rat
  end
  def __rationalize_noarg        # rb_flt_rationalize
    neg = self < 0.0
    flt = neg ? -self : self
    fr, n = Math.frexp(flt)
    f = Math.ldexp(fr, 53).to_i
    n -= 53
    if f == 0 || n >= 0
      rat = Rational(f << n, 1)
    else
      den = 2**(1 - n)
      a = 2 * f - 1
      b = 2 * f + 1
      rat = a == b ? flt.to_r : __rationalize_internal(Rational(a, den), Rational(b, den))
    end
    neg ? -rat : rat
  end
  private :__rationalize_prec, :__rationalize_noarg
end
class Numeric
  def __rationalize_internal(a, b)   # nurat_rationalize_internal
    p0, p1, q0, q1 = 0, 1, 1, 0
    while true
      c = a.ceil
      break if c < b
      k = c - 1
      p2 = k * p1 + p0
      q2 = k * q1 + q0
      t = 1.quo(b - k)
      b = 1.quo(a - k)
      a = t
      p0, q0, p1, q1 = p1, q1, p2, q2
    end
    Rational(c * p1 + p0, c * q1 + q0)
  end
  private :__rationalize_internal
end

# Rational sign predicates: a reduced Rational keeps den > 0, so the sign is the
# numerator's (Integer#< handles Fixnum and Bignum).  Complex has no </> (not
# orderable), so these stay Rational-specific rather than living on Numeric.
# Built only through Rational() / Complex() and arithmetic: CRuby undefines the
# allocator (NoMethodError, respond_to? false).
class << Rational; undef_method :allocate; end
class << Complex; undef_method :allocate; end

class Rational
  def __rationalize_prec(prec)   # nurat_rationalize (the C path's slow side)
    e = prec.abs
    neg = numerator < 0
    rat = neg ? -self : self
    a = e.equal?(0) ? rat : rat - e
    b = e.equal?(0) ? rat : rat + e
    return self if a == b
    r = __rationalize_internal(a, b)
    neg ? -r : r
  end
  private :__rationalize_prec
  # CRuby nurat_fdiv: the exact quotient, then to_f ((5/3r).fdiv(5) is 1/3.to_f, (0/1r).fdiv(-3) is 0.0)
  def fdiv(other)
    return self / 0.0 if other.is_a?(Numeric) && other.zero? && !other.is_a?(Float)
    return to_f if other.equal?(1)
    d = self / other
    d.is_a?(Float) ? d : d.to_f
  end
  def negative?; numerator < 0; end
  def positive?; numerator > 0; end
  def real?; true; end
  # coerce keeps exactness: Integer/Rational -> Rational, Float -> Float.
  # A Complex with an exact zero imaginary part is exact too; anything else is
  # not coercible (CRuby raises rather than going through Float()).
  def coerce(other)
    case other
    when Integer  then [self.class.__send__(:convert, other), self]
    when Rational then [other, self]
    when Float    then [other, to_f]
    when Complex
      if other.imaginary.zero? && !other.imaginary.is_a?(Float)
        [self.class.__send__(:convert, other.real), self]
      else
        [other, Complex(self, 0)]
      end
    else raise TypeError, "#{other.class} can't be coerced into #{self.class}"
    end
  end
end

# Complex: predicates/conversions valid only when the imaginary part is zero.
class Complex
  # denominator / numerator when a part's exact fraction does not fit a long (1e-300 is 1 / 2**996 ...): Float#to_r is exact
  def __cpx_den_slow = real.denominator.lcm(imaginary.denominator)   # nucomp_denominator: each part's own #denominator (NaN / Infinity give 1)
  def __cpx_num_slow
    d = __cpx_den_slow
    Complex(real.numerator * (d / real.denominator), imaginary.numerator * (d / imaginary.denominator))
  end
  private :__cpx_den_slow, :__cpx_num_slow
  def zero?; real.zero? && imaginary.zero?; end
  # to_i/to_f require an *exact* zero imaginary part: a Float 0.0 raises (unlike to_r).
  def to_i; (imaginary.zero? && !imaginary.is_a?(Float)) ? real.to_i : raise(RangeError, "can't convert #{self} into Integer"); end
  def to_f
    im = imaginary
    return real.to_f if !im.is_a?(Float) && im == 0
    raise RangeError, "can't convert #{self} into Float"
  end
  # nucomp_to_r: 0.0 or an exact zero (`== 0`), else the imaginary part's #to_r must be 0
  def to_r
    im = imaginary
    unless im.is_a?(Float) ? im == 0.0 : im == 0
      r = im.respond_to?(:to_r) ? im.to_r : nil
      raise RangeError, "can't convert #{self} into Rational" unless r.is_a?(Rational) && r == 0
    end
    real.to_r
  end
  def finite?; real.finite? && imaginary.finite?; end
  def infinite?; (real.infinite? || imaginary.infinite?) ? 1 : nil; end
  def real?; false; end
  def +@; self; end
  def -@; Complex(-real, -imaginary); end
  def coerce(other)
    case other
    when Complex then [other, self]
    when Numeric
      # CRuby only accepts a *real* Numeric here.
      raise TypeError, "#{other.class} can't be coerced into Complex" unless other.real?
      [Complex(other, 0), self]
    else raise TypeError, "#{other.class} can't be coerced into Complex"
    end
  end
  # CRuby formats through #to_s / #inspect of the two parts (the C version here
  # printed the raw objects).  The sign comes from signbit for a Float, so -0.0
  # is negative; a `*' goes in when the imaginary text does not end in a digit.
  private def __format(insp)
    im = imaginary
    neg = im.is_a?(Float) ? (im < 0 || (im == 0 && (1.0 / im) < 0)) : im < 0
    a = insp ? real.inspect : real.to_s
    b = im.abs
    b = insp ? b.inspect : b.to_s
    s = "#{a}#{neg ? '-' : '+'}#{b}"
    d = s.getbyte(s.bytesize - 1)
    s += "*" unless d && d >= 48 && d <= 57
    s + "i"
  end
  # Complex#+ - * / when a part is some other Numeric, a BigDecimal (korb_cpx_arith):
  # CRuby's arithmetic through each part's own #+ / #* / #quo (f_divide for /)
  private def __arith(op, other)
    a, b = real, imaginary
    cpx = other.is_a?(Complex)
    case op
    when :+ then cpx ? Complex.rect(a + other.real, b + other.imaginary) : Complex.rect(a + other, b)
    when :- then cpx ? Complex.rect(a - other.real, b - other.imaginary) : Complex.rect(a - other, b)
    when :* then cpx ? Complex.rect(a * other.real - b * other.imaginary, a * other.imaginary + b * other.real) : Complex.rect(a * other, b * other)
    else __divide(other)
    end
  end
  private def __divide(other)
    a, b = real, imaginary
    return Complex.rect(__canon(a.quo(other)), __canon(b.quo(other))) unless other.is_a?(Complex)
    c, d = other.real, other.imaginary
    if c.abs > d.abs
      r = d.quo(c); n = c * (1 + r * r)
      x = (a + b * r).quo(n); y = (b - a * r).quo(n)
    else
      r = c.quo(d); n = d * (1 + r * r)
      x = (a * r + b).quo(n); y = (b * r - a).quo(n)
    end
    return Complex.rect(x, y) if [a, b, c, d].any?(Float)
    Complex.rect(__canon(x), __canon(y))
  end
  private def __canon(x) = x.is_a?(Rational) && x.denominator == 1 ? x.numerator : x
  def to_s; __usascii(__format(false)); end
  def inspect; __usascii("(" + __format(true) + ")"); end
  private def __usascii(s) = s.ascii_only? ? s.force_encoding(Encoding::US_ASCII) : s   # CRuby's encoding
  # CRuby undefines the ordering/rounding half of Numeric on Complex.
  undef_method :%, :<, :<=, :>, :>=, :between?, :clamp, :div, :divmod,
               :floor, :ceil, :modulo, :round, :step, :truncate,
               :negative?, :positive?, :remainder
end

class Range
  # Range#bsearch with a Bignum or open bound (builtins/range.c searches fixnum ranges itself): CRuby's
  # bsearch_integer_range, probing an open side by doubling steps first.
  def __bsearch_int(&blk)
    lo, hi = self.begin, self.end
    if hi.nil?
      d = 1
      loop do
        mid = lo + d
        r = __bsearch_check(mid, &blk)
        return mid if r == :hit
        return __bsearch_range(lo, mid, false, &blk) if r
        d *= 2
      end
    elsif lo.nil?
      d = -1
      loop do
        mid = hi + d
        r = __bsearch_check(mid, &blk)
        return mid if r == :hit
        return __bsearch_range(mid, hi, false, &blk) unless r
        d *= 2
      end
    end
    __bsearch_range(lo, hi, exclude_end?, &blk)
  end
  def __bsearch_range(lo, hi, excl, &blk)
    found = nil
    hi += 1 unless excl
    lo -= 1
    while lo + 1 < hi
      mid = (hi + lo).div(2)
      r = __bsearch_check(mid, &blk)
      return mid if r == :hit
      found = mid if r == :sat
      if r then hi = mid else lo = mid end
    end
    found
  end
  # → :hit (0), :sat (true: a candidate, go smaller), true (go smaller), false (go bigger)
  def __bsearch_check(val)
    v = yield val
    case v
    when true then :sat
    when false, nil then false
    when Numeric
      cmp = v <=> 0
      cmp == 0 ? :hit : cmp < 0
    else raise TypeError, "wrong argument type #{v.class} (must be numeric, true, false or nil)"
    end
  end
  private :__bsearch_int, :__bsearch_range, :__bsearch_check
  # Range#lazy over a non-Integer begin (builtins/enumerator.c): a generator, so an endless range streams
  def __lazy_each = Enumerator.new { |y| each { |x| y << x } }.lazy
  alias_method :__lazy_c, :lazy
  private :__lazy_c
  # lazyenum_size is Range#size (a Float / beginless range raises TypeError there); the C paths only know Fixnum bounds
  def lazy
    l = __lazy_c
    l.instance_variable_set(:@__lazy_builtin, true) if instance_of?(Range) && l.class == Enumerator::Lazy   # Range#each takes no arguments: force / to_a(1) raise (CRuby)
    b = self.begin; e = self.end
    unless b.is_a?(Integer) && b.bit_length < 62 && (e.nil? || (e.is_a?(Integer) && e.bit_length < 62))
      src = self
      l.instance_variable_set(:@__lazy_size, -> { src.size })
      n = (src.size rescue nil)                  # derived lazies (map / take ...) inherit the C-level size
      l.__send__(:__set_size, n) if n.is_a?(Integer)
    end
    l
  end
  # Ruby 4.1: a new Range with both bounds clamped to min/max (or to another
  # Range's bounds).  Direct translation of CRuby range_clamp.
  def clamp(*args)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" unless (1..2).cover?(args.size)
    min, max = args
    if args.size == 1
      arg = min
      if arg.is_a?(Range)
        min, max, excl = arg.begin, arg.end, arg.exclude_end?
      elsif !arg.is_a?(Enumerator::ArithmeticSequence) && arg.respond_to?(:begin) && arg.respond_to?(:end) && arg.respond_to?(:exclude_end?)
        min, max, excl = arg.begin, arg.end, !!arg.exclude_end?   # duck-typed Range (not an ArithmeticSequence: rb_range_values)
      else
        # rb_builtin_class_name spells the singletons out rather than naming their class
        name = arg.nil? || arg.equal?(true) || arg.equal?(false) ? arg.inspect : arg.class
        raise TypeError, "wrong argument type #{name} (expected Range)"
      end
    else
      excl = false
    end

    self_beg = self.begin
    self_end = self.end
    self_excl = exclude_end?
    clamp_beg = 0
    clamp_end = 0

    if !min.nil? && !max.nil? && __clamp_cmp(min, max) > 0
      raise ArgumentError, "min argument must be less than or equal to max argument"
    end

    unless min.nil?
      if self_beg.nil? || __clamp_cmp(self_beg, min) < 0
        clamp_beg = -1
        self_beg = min
      end
      if !self_end.nil? && __clamp_cmp(self_end, min) < 0
        clamp_end = -1
        self_end = min
      end
    end
    unless max.nil?
      if clamp_beg == 0 && !self_beg.nil? && __clamp_cmp(self_beg, max) > 0
        clamp_beg = 1
        self_beg = max
      end
      if clamp_end == 0
        cmp = self_end.nil? ? 1 : __clamp_cmp(self_end, max)
        if cmp > 0
          clamp_end = 1
          self_end = max
          self_excl = excl
        elsif cmp == 0
          self_excl ||= excl
        end
      end
    end
    # Both ends landed on the same bound: self was entirely outside, so the
    # answer is the empty range at that bound.
    self_excl = true if clamp_beg != 0 && clamp_beg == clamp_end
    Range.new(self_beg, self_end, self_excl)
  end

  # <=> that reports a nil comparison the way CRuby's rb_cmperr_reason does.
  def __clamp_cmp(a, b)
    r = (a <=> b)
    return r unless r.nil?
    ::Kernel.__cmperr(a, b)
  end
  private :__clamp_cmp

  # A #succ-driven generator for an endless non-Integer range ("a".. etc.);
  # Range#each (C) returns this when it cannot materialize.
  # reverse_each with no block on a range it cannot walk backwards: the Enumerator still comes back,
  # its #size and #each raise (CRuby)
  def __reverse_each_bad_enum(msg) = to_enum(:reverse_each) { raise TypeError, msg }
  def __each_endless_enum
    r = self
    # CRuby's Range#each enumerator sizes a numeric range as Infinity and a
    # String (or other #succ-driven) one as nil.
    sz = r.begin.is_a?(::Numeric) ? ::Float::INFINITY : nil
    Enumerator.new(sz) do |y|
      cur = r.begin
      loop { y << cur; cur = cur.succ }
    end
  end
  private :__each_endless_enum
end

class Complex
  undef_method :i if method_defined?(:i)   # CRuby: Complex has no #i

  # nucomp_cmp when other is not a builtin number (the C #<=> calls this)
  private def __cmp_other(o)
    unless o.is_a?(Numeric)
      return nil unless o.respond_to?(:coerce)
      a, b = o.coerce(self)
      return a <=> b
    end
    return nil unless imaginary == 0 && !imaginary.is_a?(Float) || imaginary == 0.0
    return real <=> o if o.real?
    return nil unless o.respond_to?(:coerce)
    a, b = o.coerce(real)
    a <=> b
  end

  # f_divide(self, other, f_fdiv)
  def fdiv(o)
    if o.is_a?(Complex)
      a, b, c, d = real, imaginary, o.real, o.imaginary
      if c.abs > d.abs
        r = d.fdiv(c); n = __cf_mul(c, __cf_add(1, __cf_mul(r, r)))
        Complex.rect(__cf_add(a, __cf_mul(b, r)).fdiv(n), __cf_sub(b, __cf_mul(a, r)).fdiv(n))
      else
        r = c.fdiv(d); n = __cf_mul(d, __cf_add(1, __cf_mul(r, r)))
        Complex.rect(__cf_add(__cf_mul(a, r), b).fdiv(n), __cf_sub(__cf_mul(b, r), a).fdiv(n))
      end
    elsif o.is_a?(Numeric) && o.real?
      Complex.rect(real.fdiv(o), imaginary.fdiv(o))
    else
      raise TypeError, "#{Kernel.__cname(o)} can't be coerced into Complex" unless o.respond_to?(:coerce)
      a, b = o.coerce(self)
      a.fdiv(b)
    end
  end

  # CRuby complex.c f_add / f_mul / f_sub: the exact-zero / one shortcuts skip the operation (they keep signed zeros)
  private def __cf_add(x, y)
    return y if x.equal?(0)
    return x if y.equal?(0) && (Integer === x || Float === x || Rational === x)
    x + y
  end
  private def __cf_mul(x, y)
    if Integer === x
      return 0 if y.equal?(0) || (x.equal?(0) && Integer === y)
      return y if x.equal?(1)
      return x if y.equal?(1)
    elsif y.equal?(1)
      return x
    end
    x * y
  end
  private def __cf_sub(x, y)
    y.equal?(0) ? x : x - y
  end
  # comp_mul (with safe_mul: a Float factor against an exact-zero one counts as +-1.0, so inf * 0 is not NaN)
  private def __cf_comp_mul(ar, ai, br, bi)
    az = ar == 0; aiz = ai == 0; bz = br == 0; biz = bi == 0
    sgn = ->(v) { (v < 0 || (v == 0 && 1.0 / v < 0)) ? -1.0 : 1.0 }
    sm = ->(a, b, azero, bzero) {
      a = sgn.(a) if !azero && bzero && Float === a && !a.nan?
      b = sgn.(b) if !bzero && azero && Float === b && !b.nan?
      __cf_mul(a, b)
    }
    [__cf_sub(sm.(ar, br, az, bz), sm.(ai, bi, aiz, biz)), __cf_add(sm.(ar, bi, az, biz), sm.(ai, br, aiz, bz))]
  end

  # rb_complex_pow's Integer exponent (n != 0): the reciprocal for a negative n, then CRuby's square-and-multiply order
  # (the Float components' last digits depend on it)
  private def __pow_fix(n)
    z = self
    if n < 0
      z = Complex.rect(1, 0) / self
      n = -n
    end
    xr, xi = z.real, z.imaginary
    zr, zi = xr, xi
    if xi == 0
      zr = zr ** n
    elsif xr == 0
      zi = zi ** n
      zi = -zi if n & 2 != 0
      zr, zi = zi, zr if n & 1 == 0
    else
      while (n -= 1) != 0
        while n.even?
          tmp = __cf_sub(__cf_mul(xr, xr), __cf_mul(xi, xi))
          xi = __cf_mul(__cf_mul(2, xr), xi)
          xr = tmp
          n /= 2
        end
        zr, zi = __cf_comp_mul(zr, zi, xr, xi)
      end
    end
    Complex.rect(zr, zi)
  end

  # CRuby complex_pow_for_special_angle (the C Complex#** calls this when the base
  # is on an axis or a diagonal): exact components, ((2+0i)**-1 is ((1/2)+(0/1)*i)).
  # nil when it is not such a base after all.
  POW_DIRS__ = [[1, 0], [1, 1], [0, 1], [-1, 1], [-1, 0], [-1, -1], [0, -1], [1, -1]].freeze
  private_constant :POW_DIRS__
  private def __pow_special(n)
    re, im = real, imaginary
    if im == 0 then x = re; dir = 0
    elsif re == 0 then x = im; dir = 2
    elsif re == im then x = re; dir = 1
    elsif re == -im then x = im; dir = 3
    else return nil
    end
    if x.negative? then x = -x; dir += 4 end
    zx = dir.even? ? x ** n : ((2 * x) * x) ** n.div(2)
    zx *= x if dir.odd? && n.odd?
    zero = zx.is_a?(Float) ? 0.0 : (zx.is_a?(Rational) ? Rational(0, 1) : 0)
    d = POW_DIRS__[(dir * n) % 8]
    pick = ->(k) { k == 0 ? zero : (k == 1 ? zx : -zx) }
    Complex.rect(pick.(d[0]), pick.(d[1]))
  end

  # a real (Float / Rational) exponent: |z| ** w exactly, then CRuby's polar
  private def __pow_real(w)
    warn("in a**b, b may be too big", uplevel: 1) if w.is_a?(Integer)   # a Bignum (CRuby rb_warn)
    __polar_real(abs ** w, arg * w)
  end

  # CRuby f_complex_polar_real: exact axes, else r·cos / r·sin
  private def __polar_real(x, y)
    return Complex.rect(x, 0.0) if x == 0 || y == 0
    if y.is_a?(Float)
      return Complex.rect(-x, 0.0) if y == Math::PI
      return Complex.rect(0.0, x) if y == Math::PI / 2
      return Complex.rect(0.0, -x) if y == Math::PI / 2 + Math::PI
      return Complex.rect(x * Math.cos(y), x * Math.sin(y))
    end
    Complex(x * Math.cos(y), x * Math.sin(y))
  end
end

# CRuby's nucomp_s_convert / nurat_s_convert: the private class methods Kernel#Complex / #Rational stand on
# (ComplexSub.__send__(:convert, 1)); one or two operands, no `exception:`.
class Complex
  def self.convert(*a)
    raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 1..2)" unless (1..2).cover?(a.size)
    r = Complex(*a)
    equal?(Complex) || !r.is_a?(Complex) ? r : r.__send__(:__with_class, self)
  end
  private_class_method :convert
  private :__with_class
end
class Rational
  def self.convert(*a)
    raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 1..2)" unless (1..2).cover?(a.size)
    r = Rational(*a)
    equal?(Rational) || !r.is_a?(Rational) ? r : r.__send__(:__with_class, self)
  end
  private_class_method :convert
  private :__with_class
end

class Integer
  # Integer#[] with a Range whose bounds are not Fixnum / nil (Float, Bignum, other): CRuby's int_aref1
  private def __aref_range(r)
    b = r.begin; e = r.end; x = r.exclude_end?
    if b.nil?
      return 0 if e < 0
      e = __aref_bin(e, 1, :+) unless x
      return 0 if (self & ((1 << e) - 1)) == 0
      raise ArgumentError, "The beginless range for Integer#[] results in infinity"
    end
    c = b <=> e
    c = c.nil? ? 1 : (c > 0 ? 1 : (c < 0 ? -1 : 0))
    if !e.nil? && c < 0
      len = __aref_bin(e, b, :-)
      len = __aref_bin(len, 1, :+) unless x
      (self >> b) & ((1 << len) - 1)
    elsif c == 0
      x ? 0 : self[b]
    else
      self >> b
    end
  end

  # rb_int_plus / rb_int_minus: a non-Integer left side goes through y.coerce(x) (rb_num_coerce_bin)
  private def __aref_bin(x, y, op)
    return x.__send__(op, y) if Integer === x
    unless y.respond_to?(:coerce)
      yd = (nil.equal?(y) || true.equal?(y) || false.equal?(y) || Symbol === y || Float === y || (Integer === y && y.bit_length < 62)) ? y.inspect : y.class
      raise TypeError, "#{yd} can't be coerced into #{x.class}"
    end
    p, q = y.coerce(x)
    p.__send__(op, q)
  end

  # numeric.rb's upto / downto loop, taken when an Integer operator was redefined: `until from > to`,
  # a nil answer is ArgumentError (rb_cmperr_reason)
  private def __iter_generic(to, up)
    from = self
    until (cmp = up ? from > to : from < to)
      if cmp.nil?
        special = to.nil? || to == true || to == false || to.is_a?(Float) || to.is_a?(Symbol) ||
                  (to.is_a?(Integer) && (to.bit_length <=> 62) == -1)   # rb_cmperr: a special const (a Fixnum) or Float shows its inspect; <=>: < itself may be the redefined one
        desc = special ? to.inspect : to.class
        raise ArgumentError, "comparison of #{from.class} with #{desc} failed: comparator returned nil"
      end
      yield from
      from = up ? from.succ : from.pred
    end
    self
  end
end
