# bigdecimal — arbitrary-precision decimal arithmetic in pure Ruby.
#
# A finite value is (sign, digits, exponent): the number is
# `sign * 0.digits * 10**exponent`, i.e. `digits` is a positive Integer read as
# a fraction with the point in front of it.  That is exactly the form CRuby's
# BigDecimal#to_s prints ("0.15e1"), so the string round-trip is direct.
# Non-finite values carry digits == 0 and a `special` tag.
class BigDecimal < Numeric
  __undef_new(self)   # CRuby undefines BigDecimal.new: use Kernel#BigDecimal
  class << self                                         # and allocate too (the internal constructor keeps its own)
    alias_method :__allocate, :allocate
    def allocate = raise(TypeError, "allocator undefined for BigDecimal")
  end
  ROUND_UP          = 1
  ROUND_DOWN        = 2
  ROUND_HALF_UP     = 3
  ROUND_HALF_DOWN   = 4
  ROUND_CEILING     = 5
  ROUND_FLOOR       = 6
  ROUND_HALF_EVEN   = 7
  ROUND_MODE        = 256
  SIGN_NaN          = 0
  SIGN_POSITIVE_ZERO = 1
  SIGN_NEGATIVE_ZERO = -1
  SIGN_POSITIVE_FINITE = 2
  SIGN_NEGATIVE_FINITE = -2
  SIGN_POSITIVE_INFINITE = 3
  SIGN_NEGATIVE_INFINITE = -3
  EXCEPTION_INFINITY  = 1
  EXCEPTION_NaN       = 2
  EXCEPTION_UNDERFLOW = 4
  EXCEPTION_OVERFLOW  = 1
  EXCEPTION_ZERODIVIDE = 16
  EXCEPTION_ALL       = 255
  BASE                = 1000000000
  VERSION             = "4.1.3"

  # 20 significant digits is the default working precision for division and
  # other inexact operations (CRuby grows it from the operands' precision).
  DEFAULT_PREC = 20
  private_constant :DEFAULT_PREC

  # CRuby keeps the decimal exponent in a machine word; past that a value
  # overflows to Infinity (or underflows to zero).
  EXP_LIMIT__ = 2**63
  private_constant :EXP_LIMIT__

  @@limit      = 0
  @@round_mode = ROUND_HALF_UP
  @@exceptions = 0

  class << self
    def limit(n = nil)
      old = @@limit
      unless n.nil?
        raise TypeError, "no implicit conversion of #{BigDecimal.__desc(n, true)} into Integer" unless n.is_a?(Integer)
        raise ArgumentError, "argument must be positive" if n < 0
        @@limit = n
      end
      old
    end

    # ROUND_MODE gets/sets the rounding mode; every other flag toggles a bit in
    # the exception mask and the whole mask is returned.
    def mode(mode, value = nil)
      raise TypeError, "wrong argument type #{mode.class} (expected Integer)" unless mode.is_a?(Integer)
      if mode == ROUND_MODE
        return @@round_mode if value.nil?
        kind = __round_kind(value)                       # validates
        @@round_mode = { ceil_abs: ROUND_UP, truncate: ROUND_DOWN, half_up: ROUND_HALF_UP, half_down: ROUND_HALF_DOWN,
                         ceil: ROUND_CEILING, floor: ROUND_FLOOR, half_even: ROUND_HALF_EVEN }.fetch(kind)   # mode() answers the Integer
        return @@round_mode
      end
      unless value.nil?
        unless value == true || value == false
          raise TypeError, "second argument must be true or false"
        end
        @@exceptions = value ? (@@exceptions | mode) : (@@exceptions & ~mode)
      end
      @@exceptions
    end

    def __round_mode = @@round_mode

    def __round_kind(mode)
      case mode
      when ROUND_UP, :up then :ceil_abs
      when ROUND_DOWN, :down, :truncate then :truncate
      when ROUND_CEILING, :ceiling, :ceil then :ceil
      when ROUND_FLOOR, :floor then :floor
      when ROUND_HALF_UP, :half_up, :default then :half_up
      when ROUND_HALF_DOWN, :half_down then :half_down
      when ROUND_HALF_EVEN, :banker, :half_even then :half_even
      else raise ArgumentError, "invalid rounding mode (#{mode})"
      end
    end

    def double_fig = 16

    # how an error message names an operand: nil / true / false / a Symbol by their inspect, anything else by class
    def __desc(v, _conv = false) = (v.nil? || v == true || v == false || v.is_a?(Symbol)) ? v.inspect : v.class.to_s

    # run the block, then put the setting back (even on an exception)
    def save_rounding_mode; old = @@round_mode; yield; ensure @@round_mode = old; end
    def save_exception_mode; old = @@exceptions; yield; ensure @@exceptions = old; end
    def save_limit; old = @@limit; yield; ensure @@limit = old; end

    # "<precision>:<value>" as #_dump writes it (Psych's !ruby/object:BigDecimal too)
    def _load(str)
      m = /\A\d+:/.match(str) or raise TypeError, "load failed: invalid character in the marshaled string"
      BigDecimal(m.post_match)
    end

    def interpret_loosely(str) = __parse(str, false)

    # The internal constructor: `sign` is +1/-1, `digits` a non-negative
    # Integer with no trailing zeros, `exp` the decimal exponent.
    def __new(sign, digits, exp, special = nil)
      if special.nil? && !digits.zero?
        if exp >= EXP_LIMIT__                            # overflow
          special = :inf
          digits = 0
        elsif exp <= -EXP_LIMIT__                        # underflow to zero
          digits = 0
          exp = 0
        end
      end
      if special == :nan && (@@exceptions & EXCEPTION_NaN) != 0
        raise FloatDomainError, "Computation results to 'NaN'"   # a NaN made by an operation (0/0, Inf - Inf); a NaN operand says "in 'NaN' (Not a Number)"
      end
      if special == :inf && (@@exceptions & EXCEPTION_INFINITY) != 0
        raise FloatDomainError, "Computation results in 'Infinity'"
      end
      v = __allocate
      v.send(:__setup, sign, digits, exp, special)
      v
    end

    # the string as written: ASCII is inspected, other bytes go in raw (CRuby)
    def __quoted(str)
      s = str.to_s
      s.ascii_only? ? s.inspect : "\"#{s.b}\"".b
    end

    def __parse(str, strict)
      raise ArgumentError, "invalid value for BigDecimal(): #{BigDecimal.__quoted(str)}" if strict && /[.eEdD][^_]*\d_\s*\z/.match?(str.to_s)   # "1_" is fine, "1.5_" / "1e5_" are not (CRuby)
      s = str.to_s.strip.gsub(/(?<=\d)_(?=\d|\z)/, '')    # 12_345.67 like Float(); a trailing _ after a digit is dropped too (CRuby)
      s = s.delete_prefix("#") if /\A#[+-]?\.?\d/.match?(s)   # CRuby ignores a leading # before a number
      m = /\A([+-]?)Infinity\z/.match(s) and
        return __new(m[1] == '-' ? -1 : 1, 0, 0, :inf)
      if /\ANaN\z/.match?(s)
        raise FloatDomainError, "Computation results in 'NaN' (Not a Number)" if (@@exceptions & EXCEPTION_NaN) != 0   # a NaN literal
        return __new(1, 0, 0, :nan)
      end
      m = /\A([+-]?)(\d*)(?:\.(\d*))?(?:[eEdD]([+-]?\d+))?/.match(s)
      unless m && (!m[2].empty? || (m[3] && !m[3].empty?))
        raise ArgumentError, "invalid value for BigDecimal(): #{BigDecimal.__quoted(str)}" if strict
        return __new(s.start_with?("-") ? -1 : 1, 0, 0)   # the sign survives as -0.0 (CRuby)
      end
      if strict && m.end(0) != s.length
        raise ArgumentError, "invalid value for BigDecimal(): #{BigDecimal.__quoted(str)}"
      end
      int, frac = m[2].to_s, m[3].to_s
      exp = (m[4] || "0").to_i + int.length
      digits = (int + frac)
      # strip leading zeros (each one lowers the exponent)
      lead = digits.length - digits.sub(/\A0+/, '').length
      digits = digits[lead..] || ""
      exp -= lead
      __new(m[1] == '-' ? -1 : 1, digits.to_i, exp)
    end
  end

  private def __setup(sign, digits, exp, special)
    @sign = sign
    @special = special
    if special
      @digits = 0
      @exp = 0
    else
      # canonical form: no trailing zeros in `digits`
      if digits.zero?
        @digits = 0
        @exp = 0
      else
        while (digits % 10).zero?
          digits /= 10
        end
        @digits = digits
        @exp = exp
      end
    end
    freeze
  end
  # called from the class-level constructor, so it cannot be protected

  def __digits = @digits
  def __digits_pub = @digits
  def __exp = @exp
  def __special = @special
  protected :__digits, :__exp, :__special

  def nan? = @special == :nan
  def infinite? = @special == :inf ? @sign : nil
  def finite? = @special.nil?
  def zero? = finite? && @digits.zero?
  def nonzero? = zero? ? nil : self
  def positive? = !nan? && @sign > 0 && !zero?
  def negative? = !nan? && @sign < 0 && !zero?

  def sign
    return SIGN_NaN if nan?
    return @sign > 0 ? SIGN_POSITIVE_INFINITE : SIGN_NEGATIVE_INFINITE if @special == :inf
    return @sign > 0 ? SIGN_POSITIVE_ZERO : SIGN_NEGATIVE_ZERO if zero?
    @sign > 0 ? SIGN_POSITIVE_FINITE : SIGN_NEGATIVE_FINITE
  end

  def exponent = finite? ? @exp : 0
  # digits from the first significant one to the last, counting an integer's
  # trailing zeros and a fraction's leading ones (1e10 → 11, 0.001 → 3; CRuby)
  def precision
    return 0 if !finite? || @digits.zero?
    return __ndigits - @exp if @exp <= 0
    [__ndigits, @exp].max
  end
  def scale = finite? ? [__ndigits - @exp, 0].max : 0
  def precision_scale = [precision, scale]
  def n_significant_digits = zero? ? 0 : __ndigits
  def __ndigits = @digits.zero? ? 0 : @digits.to_s.length
  protected :__ndigits

  def to_s(fmt = nil) = __to_s(fmt)

  # #inspect must not go through #to_s: a prepended override of #to_s changes
  # only what #to_s prints (CRuby).
  def inspect = __to_s(nil)

  private def __to_s(fmt)
    if @special == :inf
      f = fmt.to_s
      return ((@sign < 0 ? "-" : f.include?("+") ? "+" : f.include?(" ") ? " " : "") + "Infinity").force_encoding(Encoding::US_ASCII)
    end
    return "NaN".dup.force_encoding(Encoding::US_ASCII) if nan?
    fmt = fmt.to_s
    group = fmt[/\d+/].to_i                              # "5" / "5F" → a space every 5 digits
    sign = @sign < 0 ? "-" : (fmt.include?("+") ? "+" : (fmt.include?(" ") ? " " : ""))
    return "#{sign}0.0".force_encoding(Encoding::US_ASCII) if @digits.zero?
    ds = @digits.to_s
    if group > 0
      body = if fmt.downcase.include?("f")
               if @exp <= 0            then ["0", "0" * (-@exp) + ds]
               elsif @exp >= ds.length then [ds + "0" * (@exp - ds.length), "0"]
               else                         [ds[0, @exp], ds[@exp..]]
               end
             else
               ["0", ds]
             end
      lead = body[0].reverse.scan(/.{1,#{group}}/).map(&:reverse).reverse.join(" ")
      tail = body[1].scan(/.{1,#{group}}/).join(" ")
      return ("#{sign}#{lead}.#{tail}" + (fmt.downcase.include?("f") ? "" : "e#{@exp}")).force_encoding(Encoding::US_ASCII)
    end
    body = if fmt.downcase.include?("f")
             if @exp <= 0            then "#{sign}0." + "0" * (-@exp) + ds
             elsif @exp >= ds.length then "#{sign}#{ds}#{'0' * (@exp - ds.length)}.0"
             else                         "#{sign}#{ds[0, @exp]}.#{ds[@exp..]}"
             end
           else
             "#{sign}0.#{ds}e#{@exp}"
           end
    body.force_encoding(Encoding::US_ASCII)               # CRuby: always US-ASCII
  end

  def to_json(*) = to_s.dump

  def to_i
    raise FloatDomainError, __domain_msg unless finite?
    return 0 if @exp <= 0 || @digits.zero?
    ds = @digits.to_s
    v = @exp >= ds.length ? @digits * 10**(@exp - ds.length) : ds[0, @exp].to_i
    @sign * v
  end
  alias to_int to_i

  def to_f
    return Float::NAN if nan?
    return @sign > 0 ? Float::INFINITY : -Float::INFINITY if @special == :inf
    to_s.to_f
  end

  def to_r
    raise FloatDomainError, __domain_msg unless finite?
    ds = @digits.to_s
    Rational(@sign * @digits, 1) * Rational(10) ** (@exp - ds.length)
  end

  def to_d = self
  def coerce(other)
    case other
    when BigDecimal then [other, self]
    when Integer then [BigDecimal(other, 0), self]
    when Rational then [BigDecimal(other, __coerce_prec), self]
    when Float then [BigDecimal(other.to_s), self]
    else raise TypeError, "#{BigDecimal.__desc(other)} can't be coerced into BigDecimal"
    end
  end

  def hash = [@sign, @digits, @exp, @special].hash
  def dup = self
  alias clone dup                                        # CRuby: the same method
  def frozen? = true

  # --- arithmetic -----------------------------------------------------------

  # Both operands as (sign*integer, shift) with a common exponent.
  private def __aligned(other)
    e = [@exp - __ndigits, other.__exp - other.__ndigits].min
    [@sign * @digits * 10**((@exp - __ndigits) - e),
     other.__sign * other.__digits * 10**((other.__exp - other.__ndigits) - e), e]
  end

  def __sign = @sign
  protected :__sign

  private def __coerce_operand(other)
    case other
    when BigDecimal then other
    when Integer    then BigDecimal(other, 0)
    when Float      then BigDecimal(other)              # rb_float_convert_to_BigDecimal: the shortest digits, cut at 16
    when Rational   then BigDecimal(other, __coerce_prec)
    else nil
    end
  end

  # CRuby's GetCoercePrec: the receiver's precision in 9-digit words, at least 32 digits
  private def __coerce_prec
    return 32 unless finite? && !zero?
    n = __ndigits; e = @exp
    [((e - 1).div(9) - (e - n).div(9) + 1) * 9, 32].max   # the 9-digit words the digits span (a->Prec)
  end

  private def __from_scaled(iv, e)
    return BigDecimal.__new(1, 0, 0) if iv.zero?
    sign = iv < 0 ? -1 : 1
    iv = iv.abs
    v = BigDecimal.__new(sign, iv, e + iv.to_s.length)
    @@limit.zero? ? v : v.__round_sig(@@limit)           # BigDecimal.limit caps every result
  end

  def +(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :+)
    return __special_add(o) if !finite? || !o.finite?
    return BigDecimal.__new(-1, 0, 0) if @digits.zero? && o.__digits.zero? && @sign < 0 && o.__sign < 0   # -0 + -0 is -0
    a, b, e = __aligned(o)
    __from_scaled(a + b, e)
  end

  def -(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :-)
    self + (-o)
  end

  def -@ = @special ? BigDecimal.__new(-@sign, 0, 0, @special) : BigDecimal.__new(-@sign, @digits, @exp)
  def +@ = self
  def abs = @sign < 0 ? -self : self

  def *(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :*)
    return __special_mul(o) if !finite? || !o.finite?
    return BigDecimal.__new(@sign * o.__sign, 0, 0) if @digits.zero? || o.__digits.zero?
    e = (@exp - __ndigits) + (o.__exp - o.__ndigits)
    __from_scaled(@sign * o.__sign * @digits * o.__digits, e)
  end

  # self * 10**n, exact (CRuby's hidden BigDecimal#_decimal_shift); n is NUM2LL
  def _decimal_shift(n)
    raise TypeError, "no implicit conversion of #{n.nil? || n == true || n == false ? n.inspect : n.class} into Integer" unless n.respond_to?(:to_int)
    n = n.to_int
    raise RangeError, "bignum too big to convert into 'long long'" if n >= 2**63 || n < -2**63
    return self if !finite?
    return BigDecimal.__new(@sign, 0, 0) if @digits.zero?
    __from_scaled(@sign * @digits, (@exp - __ndigits) + n)
  end

  def /(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :/)
    div_impl(o, 0)
  end
  # quo(value) is `/`; quo(value, digits) rounds to that many significant digits like div(value, digits)
  def quo(other, digits = nil) = digits.nil? ? self / other : div(other, digits)

  def div(other, *rest)
    o = __coerce_operand(other) or return __coerce_fallback(other, :div)
    if rest.empty?                                    # no precision → integer quotient
      raise FloatDomainError, "Computation results in 'NaN' (Not a Number)" if nan? || o.nan?
      raise ZeroDivisionError, "divided by 0" if o.zero?
      return (zero? || !o.finite? && @sign == o.__sign ? 0 : -1) if finite? && !o.finite?   # finite / ±Infinity floors to 0 or -1
      return __unlimited { self / o }.floor            # the global limit must not truncate it
    end
    prec = rest[0]
    prec = __prec_arg(prec)
    return BigDecimal.__new(1, 0, 0, :nan) if zero? && o.zero?
    div_impl(o, prec)
  end

  private def div_impl(o, prec)
    if !finite? || !o.finite?
      return BigDecimal.__new(1, 0, 0, :nan) if nan? || o.nan? || (@special == :inf && o.__special == :inf)
      return BigDecimal.__new(@sign * o.__sign, 0, 0, :inf) if @special == :inf
      return BigDecimal.__new(@sign * o.__sign, 0, 0)       # finite / Infinity
    end
    if o.zero?
      return BigDecimal.__new(1, 0, 0, :nan) if zero?     # 0/0 is NaN, not an error
      raise FloatDomainError, "Divide by zero" if (@@exceptions & EXCEPTION_ZERODIVIDE) != 0   # BigDecimal.mode(EXCEPTION_ZERODIVIDE, true)
      return BigDecimal.__new(@sign * o.__sign, 0, 0, :inf)
    end
    return BigDecimal.__new(@sign * o.__sign, 0, 0) if zero?
    if prec.zero?                                     # CRuby: the larger precision + 16, at least 32, capped by limit
      prec = [precision, o.precision].max + Float::DIG + 1
      prec = 2 * (Float::DIG + 1) if prec < 2 * (Float::DIG + 1)
      prec = @@limit if @@limit.nonzero? && @@limit < prec
    end
    n = prec + 2
    # Scale the numerator so the quotient carries n significant digits.  With
    # both operands read as 0.digits * 10**exp, the quotient's exponent is
    #   exp_a - exp_b - n + len(q)
    # (the -shift and the nd_b - nd_a from the mantissa ratio cancel to -n).
    shift = n + o.__ndigits - __ndigits
    # a long dividend asks for fewer digits than it has: scale the divisor instead
    # (10**negative is a Rational, and q must stay an Integer)
    q, r = shift >= 0 ? (@digits * 10**shift).divmod(o.__digits) : @digits.divmod(o.__digits * 10**-shift)
    q += 1 if !r.zero? && (q % 10).zero?              # sticky: a remainder is more than an exact ...0 (half cases)
    e = @exp - o.__exp - n + q.to_s.length
    BigDecimal.__new(@sign * o.__sign, q, e).__round_sig(prec)
  end

  # Round to `n` significant digits, returning a new BigDecimal.  The rounding
  # mode is BigDecimal.mode(ROUND_MODE) unless a kind is given.
  def __round_sig(n, kind = nil)
    return self if !finite? || @digits.zero? || __ndigits <= n || n <= 0
    kind ||= BigDecimal.__round_kind(BigDecimal.__round_mode)
    pow = 10**(__ndigits - n)
    q, r = @digits.divmod(pow)
    unless r.zero?
      up = case kind
           when :truncate  then false
           when :ceil      then @sign > 0
           when :floor     then @sign < 0
           when :ceil_abs  then true
           when :half_down then r * 2 > pow
           when :half_even then (r * 2 > pow) || (r * 2 == pow && q.odd?)
           else                 r * 2 >= pow
           end
      q += 1 if up
    end
    return BigDecimal.__new(@sign, q / 10, @exp + 1) if q == 10**n   # 0.99999 → 1.0000: the carry adds a digit
    BigDecimal.__new(@sign, q, @exp)
  end

  def %(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :%)
    return BigDecimal.__new(1, 0, 0, :nan) if nan? || o.nan?
    raise ZeroDivisionError, "divided by 0" if o.zero?
    return BigDecimal.__new(1, 0, 0, :nan) if !finite?
    return BigDecimal.__new(@sign, 0, 0) if zero?     # -0 % x is -0
    unless o.finite?                                     # bigdecimal 4: as divmod's remainder
      return zero? || @sign == o.__sign ? self : o
    end
    a, b, e = __aligned(o)                               # exact: no rounding of the quotient
    __from_scaled(a - b * (a / b), e)                    # Integer#/ floors
  end
  alias modulo %

  # bigdecimal 4: the quotient is an Integer, NaN / an infinite dividend raise,
  # an infinite divisor leaves the dividend (or -1 and the divisor across signs)
  def divmod(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :divmod)
    raise FloatDomainError, "Computation results in 'NaN' (Not a Number)" if nan? || o.nan?
    raise ZeroDivisionError, "divided by 0" if o.finite? && o.zero?
    if @special == :inf
      raise FloatDomainError, "Computation results in 'NaN' (Not a Number)" unless o.finite?
      raise FloatDomainError, "Computation results in '#{@sign * o.__sign < 0 ? '-' : ''}Infinity'"
    end
    return [0, BigDecimal.__new(@sign, 0, 0)] if zero?
    return (@sign == o.__sign ? [0, self] : [-1, o]) unless o.finite?
    # CRuby divides first and floors the (rounded) quotient, so the pair stays
    # consistent with `self / other` even where that division loses digits.
    q = __unlimited { self / o }.floor
    [q, __unlimited { self - BigDecimal(q, 0) * o }]
  end
  def remainder(other)
    o = __coerce_operand(other) or return __coerce_fallback(other, :remainder)
    return BigDecimal.__new(1, 0, 0, :nan) if nan? || o.nan?
    raise ZeroDivisionError, "divided by 0" if o.finite? && o.zero?
    return BigDecimal.__new(1, 0, 0, :nan) if !finite?
    return self if zero?
    return self unless o.finite?                         # |self| < Infinity: all of it remains
    a, b, e = __aligned(o)
    q = a.abs / b.abs
    q = -q if (a < 0) != (b < 0)
    __from_scaled(a - b * q, e)                          # truncating (sign of self)
  end

  def **(n)
    return BigDecimal.__new(1, 0, 0, :nan) if nan?
    raise TypeError, "wrong argument type NilClass" if n.nil?
    if !finite? && !n.is_a?(Integer) && !n.is_a?(BigDecimal)   # Infinity ** fraction (power would call back here)
      return BigDecimal("1") if n.zero?
      return self ** n.to_i if n == n.to_i
      return BigDecimal("0") if n < 0
      raise Math::DomainError, "Computation results in complex number" if @sign < 0
      return self
    end
    return power(n, 0) if n.is_a?(Rational)
    unless n.is_a?(Integer) || n.is_a?(Float) || n.is_a?(BigDecimal)
      a, b = n.coerce(self)                              # String / Symbol / Complex: the operand decides (CRuby)
      return a ** b
    end
    if n.is_a?(BigDecimal) && !n.finite?                 # an infinite / NaN exponent: decide by |self| against 1
      return BigDecimal.__new(1, 0, 0, :nan) if n.nan?
      raise Math::DomainError, "Result undefined for negative base raised to infinite power" if negative? && abs == 1
      return BigDecimal("1") if abs == 1
      big = zero? ? n < 0 : (abs > 1) == (n > 0)
      return big ? BigDecimal.__new(1, 0, 0, :inf) : BigDecimal("0")
    end
    n = n.to_i if n.is_a?(BigDecimal) && n == n.to_i
    if n.is_a?(Integer) && n.bit_length > 40 && finite? # too big to loop: decide by |self| against 1
      return BigDecimal("1") if abs == 1 && (n.even? || !negative?)
      return BigDecimal("-1") if abs == 1
      big = zero? ? n < 0 : (abs > 1) == (n > 0)
      return BigDecimal.__new(negative? && n.odd? ? -1 : 1, 0, 0, :inf) if big
      return BigDecimal("0")
    end
    unless n.is_a?(Integer)
      return power(n, 0)                                 # a fractional exponent: exp(n·log(self)) at the default precision
    end
    return BigDecimal("1") if n.zero?
    if zero?                                                # (-0) ** n is +0 for n > 0; for n < 0 -Infinity only for an odd n (CRuby)
      return BigDecimal("0") if n > 0
      return BigDecimal.__new(@sign < 0 && n.odd? ? -1 : 1, 0, 0, :inf)
    end
    if n.negative?
      # CRuby keeps at least ndigits + DOUBLE_FIG digits; a plain #/ would cut
      # the reciprocal down to the default working precision.
      pw = __unlimited { self ** (-n) }                 # CRuby: infinite precision, then 1 / pw at the `/` precision (max of precisions + 16, >= 32, capped by limit)
      return BigDecimal("1") / pw
    end
    r = BigDecimal("1")
    base = self
    k = n
    while k > 0
      r = r * base if k.odd?
      base = base * base
      k >>= 1
    end
    r
  end
  # power(n, prec): like ** but rounded to prec significant digits (0 = the default); a fractional exponent is exp(n * log(self))
  def power(n, prec = nil)
    raise ArgumentError, "#{n.inspect} can't be coerced into BigDecimal" unless n.is_a?(Integer) || n.is_a?(Float) || n.is_a?(BigDecimal) || n.is_a?(Rational)
    return self ** n if prec.nil?
    raise ArgumentError, "Negative precision for power" if prec.is_a?(Integer) && prec < 0
    prec = __prec_arg(prec)
    return self ** n if nan? || !finite? || (n.is_a?(BigDecimal) && !n.finite?)
    nb = n.is_a?(BigDecimal) ? n : n.is_a?(Rational) ? BigDecimal(n, prec.zero? ? [__ndigits, 32].max : prec + 8) : BigDecimal(n.to_s)
    # CRuby: the larger of the base's and the exponent's digits, + 16, at least 32
    digits = prec.zero? ? [__ndigits + BigDecimal.double_fig, nb.__ndigits + BigDecimal.double_fig, 32].max : prec
    if nb == nb.to_i
      r = self ** nb.to_i
      return prec.zero? ? r : r.__round_sig(prec)
    end
    raise Math::DomainError, "Computation results in complex number" if negative?
    require "bigdecimal/math"
    BigMath.exp(BigMath.log(self, digits + 4) * nb, digits + 4).__round_sig(digits)
  end

  def sqrt(prec)
    prec = __prec_arg(prec, "Negative precision for sqrt")
    raise FloatDomainError, "sqrt of 'NaN'(Not a Number)" if nan?
    raise FloatDomainError, "sqrt of negative value" if negative?
    return BigDecimal.__new(1, 0, 0, :inf) if @special == :inf
    return BigDecimal.__new(@sign, 0, 0) if zero?
    n = [prec.to_i, DEFAULT_PREC].max + 4
    # integer sqrt of digits scaled so the answer has >= n significant digits
    shift = 2 * n
    shift += 1 if ((@exp - __ndigits) - shift).odd?
    scaled = @digits * 10**shift
    r = Integer.sqrt(scaled)
    e2 = ((@exp - __ndigits) - shift) / 2 + r.to_s.length
    BigDecimal.__new(1, r, e2).__round_sig(prec > 0 ? prec : n - 2)
  end

  # --- rounding -------------------------------------------------------------

  def floor(n = nil) = __guard_special(n) { __round_to(n, :floor) }
  def ceil(n = nil)  = __guard_special(n) { __round_to(n, :ceil) }
  def truncate(n = nil) = __guard_special(n) { __round_to(n, :truncate) }

  # NaN / Infinity answer themselves when a precision is given, and raise
  # FloatDomainError only when asked for an Integer.
  private def __guard_special(n)
    return self if !finite? && !n.nil?
    yield
  end

  # the FloatDomainError text of a non-finite value (CRuby's VpException)
  private def __domain_msg
    return "Computation results in 'NaN' (Not a Number)" if nan?
    "Computation results in '#{@sign < 0 ? '-' : ''}Infinity'"
  end

  def round(*args, half: (no_half = true; nil))
    n = args[0]
    unless args.empty? || n.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{BigDecimal.__desc(n)} into Integer" unless n.respond_to?(:to_int)
      n = n.to_int
    end
    mode = args.length > 1 ? args[1] : @@round_mode
    kind = BigDecimal.__round_kind(mode)
    unless no_half
      kind = case half&.to_s
             when nil then kind
             when "up" then :half_up
             when "down" then :half_down
             when "even" then :half_even
             else raise ArgumentError, "invalid rounding mode (#{half})"
             end
      n ||= 0                                            # the keyword form answers a BigDecimal
    end
    # round / round(n <= 0) with no mode answers an Integer (so NaN / Infinity raise); a mode, a keyword or n > 0 answers a BigDecimal
    int_result = no_half && args.length <= 1 && (n.nil? || n.to_i <= 0)
    return self if !finite? && !int_result               # round(n) leaves NaN/Infinity alone
    r = __round_to(n, kind)
    int_result && r.is_a?(BigDecimal) ? r.to_i : r
  end

  private def __round_to(n, kind)
    raise FloatDomainError, __domain_msg unless finite?
    digits = n.nil? ? 0 : n.to_i
    return BigDecimal.__new(@sign, 0, 0) if kind == :ceil_abs && digits < 0 && @exp <= 0 && !@digits.zero?   # ROUND_UP of a value below 1 to a tens place is 0 (CRuby)
    ds = @digits.to_s
    keep = @exp + digits                      # significant digits to keep
    if keep >= ds.length
      return n.nil? ? to_i : self             # nothing to drop
    end
    if keep <= 0
      dropped = @digits
      kept = 0
    else
      kept, dropped = @digits.divmod(10**(ds.length - keep))
    end
    pow = 10**(ds.length - keep)                       # the unit of the kept place (keep < 0: 0.05.round(0) is a twentieth of it, not half)
    unless dropped.zero?
      up = case kind
           when :truncate  then false
           when :ceil      then @sign > 0
           when :floor     then @sign < 0
           when :ceil_abs  then true
           when :half_down then dropped * 2 > pow
           when :half_even then (dropped * 2 > pow) || (dropped * 2 == pow && kept.odd?)
           else                 dropped * 2 >= pow
           end
      kept += 1 if up
    end
    carry = keep > 0 && kept == 10**keep ? 1 : 0     # 99.99 → 100.0: the carry adds a digit
    value = kept.zero? ? BigDecimal.__new(@sign, 0, 0)
                       : BigDecimal.__new(@sign, kept, @exp + carry - (keep > 0 ? 0 : keep)).__rescale(keep, digits)
    n.nil? ? value.to_i : value
  end

  # Rebuild with `keep` significant digits at decimal position `digits`.
  def __rescale(keep, digits)
    return self if @digits.zero?
    BigDecimal.__new(@sign, @digits, keep > 0 ? @exp : -digits + __ndigits)
  end
  protected :__rescale

  def fix = finite? ? BigDecimal(truncate(0).to_s) : self
  def frac
    return self unless finite?
    r = self - fix
    r.zero? ? BigDecimal.__new(@sign, 0, 0) : r      # CRuby keeps the sign of a zero fraction
  end

  def add(other, prec)
    prec = __prec_arg(prec)
    r = __unlimited { self + other }
    prec.zero? ? (@@limit.zero? ? r : r.__round_sig(@@limit)) : r.__round_sig(prec)
  end
  def sub(other, prec)
    prec = __prec_arg(prec)
    r = __unlimited { self - other }
    prec.zero? ? (@@limit.zero? ? r : r.__round_sig(@@limit)) : r.__round_sig(prec)
  end
  def mult(other, prec)
    prec = __prec_arg(prec)
    r = __unlimited { self * other }
    prec.zero? ? (@@limit.zero? ? r : r.__round_sig(@@limit)) : r.__round_sig(prec)
  end

  # Run a block with BigDecimal.limit suspended (an explicit precision argument
  # takes priority over the global limit).
  private def __unlimited
    saved = @@limit
    @@limit = 0
    begin
      yield
    ensure
      @@limit = saved
    end
  end

  # --- comparison -----------------------------------------------------------

  def <=>(other)
    o = __coerce_operand(other)
    if o.nil? && other.respond_to?(:coerce)     # any Numeric-ish via #coerce
      a, b = other.coerce(self)
      return a <=> b
    end
    return nil if o.nil?
    return nil if nan? || o.nan?
    if @special == :inf || o.__special == :inf
      a = @special == :inf ? @sign * 2 : (zero? ? 0 : @sign)
      b = o.__special == :inf ? o.__sign * 2 : (o.zero? ? 0 : o.__sign)
      return a <=> b if a != b || @special == :inf || o.__special == :inf
    end
    a, b, = __aligned(o)
    a <=> b
  end

  def ==(other)
    return false if nan?
    c = (self <=> other)
    !c.nil? && c.zero?
  end
  alias === ==
  alias eql? ==                                          # CRuby: the same method

  def <(other)  = __cmp_op(other, :<)
  def <=(other) = __cmp_op(other, :<=)
  def >(other)  = __cmp_op(other, :>)
  def >=(other) = __cmp_op(other, :>=)

  # a precision argument: an Integer (or to_int), never negative
  private def __prec_arg(prec, negmsg = "negative precision")
    unless prec.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{BigDecimal.__desc(prec)} into Integer" unless prec.respond_to?(:to_int)
      prec = prec.to_int
    end
    raise ArgumentError, negmsg if prec < 0
    prec
  end

  private def __cmp_op(other, op)
    return false if nan?                                 # any comparison with NaN is false
    o = __coerce_operand(other)
    return false if o&.nan?
    c = (self <=> other)
    raise ArgumentError, "comparison of BigDecimal with #{BigDecimal.__desc(other)} failed: coercion was not possible" if c.nil?
    c.send(op, 0)
  end

  private def __coerce_fallback(other, op)
    if other.respond_to?(:coerce)
      a, b = other.coerce(self)
      return a.send(op, b)
    end
    raise TypeError, "#{BigDecimal.__desc(other)} can't be coerced into BigDecimal"
  end

  # BigDecimal.mode(EXCEPTION_NaN, true) and a NaN operand
  private def __nan_operand!(o)
    raise FloatDomainError, "Computation results in 'NaN' (Not a Number)" if (nan? || o.nan?) && (@@exceptions & EXCEPTION_NaN) != 0
  end

  private def __special_add(o)
    __nan_operand!(o)
    return BigDecimal.__new(1, 0, 0, :nan) if nan? || o.nan?
    if @special == :inf && o.__special == :inf
      return @sign == o.__sign ? self : BigDecimal.__new(1, 0, 0, :nan)
    end
    @special == :inf ? self : o
  end

  private def __special_mul(o)
    __nan_operand!(o)
    return BigDecimal.__new(1, 0, 0, :nan) if nan? || o.nan?
    return BigDecimal.__new(1, 0, 0, :nan) if (zero? && o.__special == :inf) || (o.zero? && @special == :inf)
    BigDecimal.__new(@sign * o.__sign, 0, 0, :inf)
  end

  # CRuby writes how many base-10**9 words the digits span, times 9 ("9:0.9e0", "18:0.125e2")
  def _dump(_limit = nil)
    return "9:#{to_s}".b if zero? || nan? || infinite?    # binary: no encoding ivar in the Marshal bytes (CRuby)
    _, ds, _, e = split
    n = ds.sub(/0+\z/, "").size
    "#{((e - 1).div(9) - (e - n).div(9) + 1) * 9}:#{to_s}".b
  end
  def split
    return [0, "NaN", 10, 0] if nan?
    return [@sign, "Infinity", 10, 0] if @special == :inf
    [sign <=> 0, @digits.to_s, 10, @exp]
  end

  NAN      = __new(1, 0, 0, :nan)
  INFINITY = __new(1, 0, 0, :inf)
end

# Kernel#BigDecimal(value, exception: true) — the public constructor.
module Kernel
  def BigDecimal(value, precision = (omitted = true; 0), exception: true)
    raise ArgumentError, "expected true or false as exception: #{exception.inspect}" unless exception == true || exception == false
    raise TypeError, "no implicit conversion of String into Integer" if precision.is_a?(String)
    if precision.is_a?(Integer) && precision < 0
      raise ArgumentError, "negative precision" if exception
      return nil
    end
    case value
    when BigDecimal then value
    when Integer
      return BigDecimal.__new(1, 0, 0) if value.zero?
      s = value.abs.to_s
      BigDecimal.__new(value.negative? ? -1 : 1, s.to_i, s.length)
    when Float
      return BigDecimal.__new(1, 0, 0, :nan) if value.nan?
      return BigDecimal.__new(value > 0 ? 1 : -1, 0, 0, :inf) if value.infinite?
      raise ArgumentError, "negative precision" if precision.to_i < 0
      raise ArgumentError, "precision too large." if precision.to_i > Float::DIG + 1
      if precision.to_i > 0 && !value.zero? && value.abs < Float::MIN    # a subnormal (not +-0.0: the sign stays with the parsed "-0.0"): the exact binary value, not the shortest digits (CRuby)
        k = value.abs.to_r.denominator.bit_length - 1
        ds = value.abs.to_r.numerator * 5**k
        return BigDecimal.__new(value < 0 ? -1 : 1, ds, ds.to_s.length - k).__round_sig(precision.to_i, :half_even)
      end
      v = BigDecimal.__parse(value.to_s, false)
      # no precision (bigdecimal 3.3+): the shortest digits, cut at 16 significant (CRuby truncates)
      precision.to_i > 0 ? v.__round_sig(precision.to_i, :half_even) : v.__round_sig(Float::DIG + 1, :truncate)   # CRuby rounds a Float half-even
    when Rational                                        # precision 0: #div's own (bigdecimal 4: as `/`)
      if omitted
        raise ArgumentError, "can't omit precision for a Rational." if exception
        return nil
      end
      raise ArgumentError, "negative precision" if precision.to_i < 0
      BigDecimal(value.numerator, 0).div(BigDecimal(value.denominator, 0), precision.to_i)
    when Complex                                         # only a zero imaginary part converts (CRuby)
      unless value.imaginary.zero?
        raise ArgumentError, "Unable to make a BigDecimal from non-zero imaginary number" if exception
        return nil
      end
      omitted ? BigDecimal(value.real, exception: exception) : BigDecimal(value.real, precision, exception: exception)
    when nil
      raise TypeError, "can't convert nil into BigDecimal" if exception
      nil
    when String                                        # the digits as written: the precision is not applied (CRuby)
      if value.include?("\0")
        raise ArgumentError, "string contains null byte" if exception
        return nil
      end
      begin
        BigDecimal.__parse(value, true)
      rescue ArgumentError
        raise if exception
        return nil
      end
    else
      if value.respond_to?(:to_str)
        BigDecimal(value.to_str, precision, exception: exception)
      elsif exception
        raise TypeError, "can't convert #{value == true || value == false ? value.inspect : value.class} into BigDecimal"
      end
    end
  end
  module_function :BigDecimal
end

class Integer
  def to_d = BigDecimal(self, 0)
end

class Float
  def to_d(prec = 0) = BigDecimal(self, prec)
end

class String
  # #to_d is the LOOSE parse: it takes the leading numeric part and yields 0 for
  # a string that does not start with one (unlike Kernel#BigDecimal).
  def to_d = BigDecimal.__parse(self, false)
end

class NilClass
  def to_d = BigDecimal("0")
end

class Rational
  def to_d(prec = 0) = BigDecimal(self, prec)
end

class Complex
  def to_d(prec = 0)
    BigDecimal(self) unless imag.zero? # raises
    BigDecimal(real, prec)
  end
end

# BigMath — the transcendental functions, computed by series to `prec`
# significant digits.  Enough for the documented API; not tuned for speed.
module BigMath
  module_function

  def __chk_prec(prec, name)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(prec)} into Integer" unless prec.respond_to?(:to_int)
    prec = prec.to_int
    raise ArgumentError, "Zero or negative precision for #{name}" if prec <= 0
    prec
  end

  def exp(x, prec)
    prec = __chk_prec(prec, :exp)
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan?
    return x.infinite? == 1 ? BigDecimal("Infinity") : BigDecimal("0") if x.infinite?
    # the result's exponent would overflow
    return BigDecimal("Infinity") if x > BigDecimal("1e19")
    return BigDecimal("0") if x < BigDecimal("-1e19")
    n = prec + 10
    m = 0                                            # a large |x|: exp(x / 2**m) squared m times (the series alone runs out of terms / digits)
    if x.abs >= 10
      m = x.exponent + 4
      n += (m * 0.31).ceil + 5
      x = x * (BigDecimal(5)**m) * BigDecimal("1e-#{m}")   # exactly x / 2**m
    end
    term = BigDecimal("1")
    sum = BigDecimal("1")
    (1..(n * 4)).each do |k|
      term = (term * x).div(BigDecimal(k, 0), n)
      break if term.zero?
      sum = sum + term
      break if term.abs < BigDecimal("1e-#{n}")
    end
    m.times { sum = (sum * sum).__round_sig(n) }
    sum.__round_sig(prec)
  end

  def log(x, prec)
    prec = __chk_prec(prec, :log)
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    raise Math::DomainError, "Negative argument for log" if x.negative? && !x.zero?
    return BigDecimal("-Infinity") if x.zero?
    return BigDecimal("Infinity") if x.infinite? == 1
    return BigDecimal("NaN") if x.nan?
    n = prec + 10
    # atanh series: log(x) = 2*atanh((x-1)/(x+1)), fastest near 1, so scale by
    # powers of ten first.
    shift = x.exponent
    x = BigDecimal.__new(1, x.__digits_pub, 0)
    z = (x - 1).div(x + 1, n)
    z2 = z.mult(z, n)
    term = z
    sum = z
    k = 3
    while !term.zero? && term.abs > BigDecimal("1e-#{n}")
      term = term.mult(z2, n)
      sum = sum + term.div(BigDecimal(k, 0), n)
      k += 2
    end
    ln10 = LOG10__(n)
    (sum * 2 + ln10 * shift).__round_sig(prec)
  end

  def LOG10__(n)
    # log(10) = 2*atanh(9/11)
    z = BigDecimal(9, 0).div(BigDecimal(11, 0), n)
    z2 = z.mult(z, n)
    term = z
    sum = z
    k = 3
    while term.abs > BigDecimal("1e-#{n}")
      term = term.mult(z2, n)
      sum = sum + term.div(BigDecimal(k, 0), n)
      k += 2
    end
    sum * 2
  end

  def PI(prec)
    raise ArgumentError, "Zero or negative precision for PI" if prec.to_i <= 0
    n = prec + 10
    # Machin: pi/4 = 4*atan(1/5) - atan(1/239)
    (__atan_inv(5, n) * 4 - __atan_inv(239, n)).mult(BigDecimal(4, 0), n).__round_sig(prec)
  end

  def E(prec)
    raise ArgumentError, "Zero or negative precision for E" if prec.to_i <= 0
    exp(BigDecimal("1"), prec)
  end

  def sqrt(x, prec) = BigDecimal(x, prec).sqrt(prec)

  def sin(x, prec)
    raise ArgumentError, "Zero or negative precision for sin" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan? || x.infinite?
    __series(x, prec, true)
  end

  def cos(x, prec)
    raise ArgumentError, "Zero or negative precision for cos" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan? || x.infinite?
    __series(x, prec, false)
  end

  def atan(x, prec)
    raise ArgumentError, "Zero or negative precision for atan" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan?
    n = prec + 10
    if x.abs > BigDecimal("1")
      s = x.negative? ? -1 : 1
      return (PI(n).div(BigDecimal(2, 0), n) * s - atan(BigDecimal("1").div(x, n), n)).__round_sig(prec)
    end
    # Halve the argument until the series converges quickly (at |x| == 1 the
    # plain series does not converge at all):
    #   atan(x) = 2 * atan(x / (1 + sqrt(1 + x^2)))
    halvings = 0
    while x.abs > BigDecimal("0.5")
      x = x.div(BigDecimal("1") + (BigDecimal("1") + x.mult(x, n)).sqrt(n), n)
      halvings += 1
    end
    term = x
    sum = x
    x2 = x.mult(x, n)
    k = 3
    while !term.zero? && term.abs > BigDecimal("1e-#{n}")
      term = term.mult(x2, n)
      sum = sum + (term.div(BigDecimal(k, 0), n)) * (k % 4 == 3 ? -1 : 1)
      k += 2
    end
    halvings.times { sum = sum * 2 }
    sum.__round_sig(prec)
  end

  def tan(x, prec)
    raise ArgumentError, "Zero or negative precision for tan" if prec.to_i <= 0
    p2 = prec + 10
    sin(x, p2).div(cos(x, p2), prec)
  end

  def cbrt(x, prec)
    raise ArgumentError, "Zero or negative precision for cbrt" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan?
    return x if x.infinite? || x.zero?
    neg = x.negative?
    x = -x if neg
    n = prec + 10
    ex = x.exponent / 3
    x = x._decimal_shift(-3 * ex)
    y = BigDecimal(Math.cbrt(x.to_f), 0)
    (n + 5).times do
      ny = (y * 2 + x.div(y, n).div(y, n)).div(3, n)
      break if ny == y
      y = ny
    end
    y = y._decimal_shift(ex)
    (neg ? -y : y).__round_sig(prec)
  end

  def hypot(x, y, prec)
    raise ArgumentError, "Zero or negative precision for hypot" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    y = BigDecimal(y, prec) unless y.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan? || y.nan?
    return BigDecimal("Infinity") if x.infinite? || y.infinite?
    n = prec + 10
    sqrt(x.mult(x, n) + y.mult(y, n), prec)
  end

  def log2(x, prec) = __logb(x, prec, 2, :log2)
  def log10(x, prec) = __logb(x, prec, 10, :log10)

  def __logb(x, prec, base, name)
    raise ArgumentError, "Zero or negative precision for #{name}" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan?
    return BigDecimal("Infinity") if x.infinite? == 1
    n = prec + 15
    v = log(x, n).div(log(BigDecimal(base, 0), n), n)
    # half-up first so that log(b**k) is exactly k in every rounding mode
    v = v.round(prec + 10 - (v.exponent < 0 ? v.exponent : 0), BigDecimal::ROUND_HALF_UP)
    v.__round_sig(prec)
  end

  def erf(x, prec)
    raise ArgumentError, "Zero or negative precision for erf" if prec.to_i <= 0
    x = BigDecimal(x, prec) unless x.is_a?(BigDecimal)
    return BigDecimal("NaN") if x.nan?
    return BigDecimal(x.infinite?, 0) if x.infinite?
    return BigDecimal("0") if x.zero?
    n = prec + 10 + (x.to_f ** 2 * 0.44).ceil
    x2 = x.mult(x, n)
    term = x
    sum = x
    k = 0
    while !term.zero? && term.abs > BigDecimal("1e-#{n}")
      k += 1
      term = -term.mult(x2, n).div(BigDecimal(k, 0), n)
      sum = sum + term.div(BigDecimal(2 * k + 1, 0), n)
    end
    (sum * 2).div(sqrt(PI(n), n), n).__round_sig(prec)
  end

  def __atan_inv(m, n)
    z = BigDecimal(1, 0).div(BigDecimal(m, 0), n)
    z2 = z.mult(z, n)
    term = z
    sum = z
    k = 3
    while term.abs > BigDecimal("1e-#{n}")
      term = term.mult(z2, n)
      sum = sum + term.div(BigDecimal(k, 0), n) * (k % 4 == 3 ? -1 : 1)
      k += 2
    end
    sum
  end

  def __series(x, prec, odd)
    n = prec + 10
    term = odd ? x : BigDecimal("1")
    sum = term
    x2 = x.mult(x, n)
    k = odd ? 2 : 1
    sign = -1
    while !term.zero? && term.abs > BigDecimal("1e-#{n}")
      term = term.mult(x2, n).div(BigDecimal(k * (k + 1), 0), n)
      sum = sum + term * sign
      sign = -sign
      k += 2
    end
    sum.__round_sig(prec)
  end
end
