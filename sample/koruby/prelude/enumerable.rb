# Enumerable — defined in terms of #each (the only method a host class must
# provide).  Loaded as part of the koruby prelude.
module Enumerable
  # Gather multi-yields like CRuby: `yield 1, 2` → element [1, 2]; a single value
  # stays as-is.  Collection/search use the gathered element; methods that call a
  # user block forward the raw values so block arity destructures them.  For a
  # single-value each, `a.size == 1` so behaviour is unchanged.
  def __each_el; each { |*a| yield(a.size <= 1 ? a[0] : a); nil }; end   # nil: a kept block answers nil (a C block function)
  # enum_yield for a lambda (the callers ask Proc#__fb? once: a lambda but not a Symbol's, which takes the element either way; a plain block keeps its own loop): 2+ values go packed by
  # rb_yield_force_blockarg (the lambda binds them like a proc), one value as it is, none as none.
  private def __fbc(pb, blk, w) = ((n = w.size) > 1 ? pb.call(w) : n == 1 ? blk.call(w[0]) : blk.call)
  # Yields (the element, the block's value) for each yield of #each; pair: Hash#each hands over key and value (find only).
  private def __fb_each(blk, pair: false)
    pb = blk.__send__(:__blockarg_proc)
    each(&(::Proc.new { |*w|
      n = w.size
      if n > 1 then yield(w, pb.call(w)) else yield(w[0], (n == 1 ? blk.call(w[0]) : blk.call)) end
      nil
    }).__send__(:__builtin_params, pair ? 0xe0 : 0xc0))
  end
  private def __fb_filter(blk, want)   # its own loop: one block level less per element than __fb_each
    pb = blk.__send__(:__blockarg_proc); r = []
    each { |*w|
      if w.size == 1 then e = w[0]; v = blk.call(e) else e = w.empty? ? nil : w; v = __fbc(pb, blk, w) end
      r << e if (v ? want : !want)
      nil
    }
    r
  end
  # Enumerable#map is rb_lambda_call: the values go on as yielded (a lambda checks their number), and the block #each gets
  # answers the user block's own required count (Hash#each looks at it)
  private def __map_fb(blk)
    r = []
    ar = blk.arity
    req = ar < 0 ? -ar - 1 : ar
    ps = blk.parameters
    if ps.size == 1 && ps[0][0] == :req                  # ->(x) { }: the block itself checks for one value
      each(&->(a) { r << blk.call(a); nil }.__send__(:__builtin_params, 0x81))
      return r
    end
    rest = ps.any? { |t, _| t == :rest }
    each(&(::Proc.new { |*w| r << blk.call(*w); nil }).__send__(:__builtin_params, 0x80 | (rest ? 0x40 : 0) | (req > 1 ? 0x20 : 0) | (req > 31 ? 31 : req)))
    r
  end
  # rb_to_int: an Integer as-is, else #to_int, else TypeError (not NoMethodError).
  def __as_int(n)
    unless Integer === n
      raise TypeError, "no implicit conversion of #{Kernel.__cname(n)} into Integer" unless Kernel.__resp(n, :to_int)
      c = n
      n = n.to_int
      raise TypeError, "can't convert #{c.class} into Integer (#{c.class}#to_int gives #{n.nil? ? "nil" : n.equal?(true) ? "true" : n.equal?(false) ? "false" : n.class})" unless n.is_a?(Integer)
    end
    raise RangeError, "bignum too big to convert into 'long'" if n >= 2**63 || n < -2**63   # NUM2LONG
    n
  end
  # each_slice / each_cons take NUM2LONG: a NaN / Inf Float is a RangeError (Array's C path words it)
  def __as_slice_n(n)
    [].each_slice(n) if Float === n && !(n.abs < 4.6e18)
    __as_int(n)
  end
  # the block `each` gets has the caller's block's arity (CRuby: an #each may look at it)
  def map(&blk)
    return __to_enum_sized(__callee__) unless blk
    return __map_fb(blk) if blk.__send__(:__map_cold?)
    r = []
    case blk.arity
    when 1 then each { |a| r << blk.call(a) }
    when 2 then each { |a, b| r << blk.call(a, b) }
    when 0 then each { r << blk.call }
    when -1 then each { |*a| r << blk.call(*a) }
    else
      return __map_fb(blk) unless blk.lambda?   # a Symbol's
      each { |*a| r << blk.call(*a) }
    end
    r
  end
  alias collect map
  # filter methods pass the GATHERED element (a single Array when each yields
  # multiple) to the block; the block auto-splats by its arity. (map/flat_map
  # spread instead: a 1-arg block gets the first value.)
  def select(&blk); return __to_enum_sized(__callee__) unless blk; return __fb_filter(blk, true) if blk.__send__(:__fb?); r = []; each { |*a| e = a.size <= 1 ? a[0] : a; r << e if blk.call(e) }; r; end
  alias filter select
  alias find_all select
  def reject(&blk); return __to_enum_sized(:reject) unless blk; return __fb_filter(blk, false) if blk.__send__(:__fb?); r = []; each { |*a| e = a.size <= 1 ? a[0] : a; r << e unless blk.call(e) }; r; end
  # enum_grep is C: with a block, === sets the caller's $~ (the block reads it); a plain Regexp without one leaves $~ alone
  def grep(pattern, &blk)
    __caller_backref()
    r = []
    if !blk && Regexp === pattern && Regexp.equal?(pattern.class) then each { |*a| e = a.size <= 1 ? a[0] : a; r << e if pattern.match?(e) }
    elsif blk && blk.__send__(:__fb?) then pb = blk.__send__(:__blockarg_proc); each { |*w| r << __fbc(pb, blk, w) if pattern === (w.size <= 1 ? w[0] : w); nil }
    else each { |*a| e = a.size <= 1 ? a[0] : a; r << (blk ? blk.call(e) : e) if pattern === e }
    end
    r
  end
  def grep_v(pattern, &blk)
    __caller_backref()
    r = []
    if !blk && Regexp === pattern && Regexp.equal?(pattern.class) then each { |*a| e = a.size <= 1 ? a[0] : a; r << e unless pattern.match?(e) }
    elsif blk && blk.__send__(:__fb?) then pb = blk.__send__(:__blockarg_proc); each { |*w| r << __fbc(pb, blk, w) unless pattern === (w.size <= 1 ? w[0] : w); nil }
    else each { |*a| e = a.size <= 1 ? a[0] : a; r << (blk ? blk.call(e) : e) unless pattern === e }
    end
    r
  end
  # chain(*others) → an Enumerator over self's elements followed by each other's.
  # (koruby's Enumerator is eager, so this materializes; fine for finite sources.)
  def chain(*others)
    ch = Enumerator::Chain.new(self, *others)
    (is_a?(Enumerator::Lazy) || others.any?(Enumerator::Lazy)) ? ch.lazy : ch   # CRuby's new_enum_chain: any lazy member makes the chain lazy
  end
  def flat_map(&blk); return __to_enum_sized(__callee__) unless blk; r = []; each { |*a| v = blk.call(*a); if v.is_a?(Array); r.concat(v); elsif v.respond_to?(:to_ary); ary = v.to_ary; if ary.is_a?(Array); r.concat(ary); elsif ary.nil?; r << v; else; raise TypeError, "can't convert #{Kernel.__cname(v)} into Array (#{Kernel.__cname(v)}#to_ary gives #{Kernel.__cname(ary)})"; end; else; r << v; end }; r; end
  def find(ifnone = (no_arg = true; nil), &blk); return (no_arg ? __to_enum_sized(__callee__) : __to_enum_sized(__callee__, ifnone)) unless blk; res = nil; found = false; if blk.__send__(:__fb?) then __fb_each(blk, pair: true) { |e, v| if v; res = e; found = true; break; end } else each { |*a| e = a.size <= 1 ? a[0] : a; if blk.call(e); res = e; found = true; break; end } end; found ? res : (ifnone ? ifnone.call : nil); end
  alias detect find
  def to_a(*args, **kw)
    r = []
    unless kw.empty?                                     # each(foo:) — the keywords go to #each too
      each(*args, **kw) { |*a| r << (a.size <= 1 ? a[0] : a); nil }
      return r
    end
    if args.empty?   # __each_el indirection: a literal block handed straight to a
                     # callee with an &b param is lost when THIS method runs under a
                     # to_enum-forwarded (CPROC) block — see todo.md
      __each_el { |e| r << e }
    else
      each(*args) { |*a| r << (a.size <= 1 ? a[0] : a); nil }   # extra args go to #each (CRuby)
    end
    r
  end
  # Stream through #each: materialising with #to_a hangs on an infinite custom
  # source (`Inf.new.lazy.map { }.first(3)`), which is the whole point of lazy.
  def lazy
    e = to_enum(:each).lazy
    src = self
    e.instance_variable_set(:@__lazy_size, -> { src.respond_to?(:size) ? src.size : nil })   # lazyenum_size
    e.instance_variable_set(:@__lazy_src, src)                                               # #each(*args) re-drives it
    e.__send__(:__lazy_show, src)                                                            # #inspect names src
    e
  end
  def to_h(*args, &blk); h = {}; each(*args) { |*a| pair = blk ? blk.call(*a) : (a.size <= 1 ? a[0] : a); pair = pair.to_ary if !pair.is_a?(Array) && pair.respond_to?(:to_ary); raise TypeError, "wrong element type #{pair.nil? || pair.equal?(true) || pair.equal?(false) ? pair.inspect : pair.class} (expected array)" unless pair.is_a?(Array); raise ArgumentError, "element has wrong array length (expected 2, was #{pair.size})" unless pair.size == 2; h[pair[0]] = pair[1] }; h; end
  alias entries to_a
  def count(*args, &blk); raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1)" if args.size > 1; n = 0; if args.size > 0; warn("given block not used", uplevel: 1) if blk; item = args[0]; __each_el { |x| n += 1 if (x.equal?(item) || x == item) }; elsif blk; each { |*a| n += 1 if blk.call(*a) }; else; each { |*a| n += 1 }; end; n; end
  def include?(v); __each_el { |e| return true if (e.equal?(v) || e == v) }; false; end
  alias member? include?
  def first(*args)
    if args.empty?                         # no argument → the first element (an explicit nil is NOT "no arg")
      r = nil; __each_el { |e| r = e; break }   # break, not return: a kept block called later is an "unexpected break" (CRuby)
      return r
    end
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..1)" if args.size > 1
    n = args[0]
    unless Integer === n                # coerce via #to_int; a non-numeric arg (incl. nil) is a TypeError
      raise TypeError, "no implicit conversion of #{n.nil? ? "nil" : n.equal?(true) ? "true" : n.equal?(false) ? "false" : n.class} into Integer" unless n.respond_to?(:to_int)
      n = n.to_int
    end
    raise ArgumentError, "attempt to take negative size" if n < 0
    raise RangeError, "bignum too big to convert into 'long'" if n > 0x7fffffffffffffff
    return [] if n == 0                    # CRuby never calls #each at all
    r = []; c = 0
    __each_el { |e| r << e; c += 1; break if c >= n }   # break on the n-th, not on the (n+1)-th yield
    r
  end
  # reduce/inject: (sym) | (init, sym) | { block } | (init) { block }.
  def reduce(*args)
    warn("given block not used", uplevel: 1) if args.size >= 2 && block_given?   # (init, sym) wins over the block
    if block_given? && args.size < 2
      if args.size >= 1 then acc = args[0]; f = false else acc = nil; f = true end
      __each_el { |x| if f then acc = x; f = false else acc = yield(acc, x) end }
      return acc
    end
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" if args.empty? || args.size > 2
    if args.size >= 2 then acc = args[0]; op = args[1]; f = false else op = args[0]; acc = nil; f = true end
    # the operator/method-name arg is a Symbol/String, or #to_str-coercible; else TypeError.
    unless Symbol === op || String === op
      raise TypeError, "#{op.inspect} is not a symbol nor a string" unless Kernel.__resp(op, :to_str)
      op = op.to_str
    end
    __each_el { |x| if f then acc = x; f = false else acc = acc.public_send(op, x) end }
    acc
  end
  alias inject reduce
  # Kahan-Babuška compensated summation once the running total and the addend are
  # both Float (matches CRuby's precise Float sum); exact for Integer/Rational.
  # CRuby's sum_iter: once a Float meets a numeric sum (or the init is one) the rest is Kahan-Babuska in `f`
  def sum(init = 0, &blk)
    unless is_a?(::Range) || is_a?(::Enumerator::ArithmeticSequence)   # enum_sum's rb_range_values: begin, end, exclude_end? in turn, each only if it answers
      if respond_to?(:begin, true) && (b = __send__(:begin); respond_to?(:end, true)) && (e = __send__(:end); respond_to?(:exclude_end?, true))
        x = __send__(:exclude_end?)
        if !blk && !init.is_a?(Float) && b.is_a?(Integer) && e.is_a?(Integer)   # int_range_sum
          e -= 1 if x
          return e >= b ? init + (e - b + 1) * (e + b) / 2 : init
        end
      end
    end
    s = init; fl = init.is_a?(Float); f = fl ? init : 0.0; comp = 0.0
    each do |*a|
      x = blk ? blk.call(a.size <= 1 ? a[0] : a) : (a.size <= 1 ? a[0] : a)
      if !fl && x.is_a?(Float) && (s.is_a?(Integer) || s.is_a?(Float) || s.is_a?(Rational))
        fl = true; f = s.to_f; comp = 0.0
      end
      if fl
        if x.is_a?(Float) || x.is_a?(Integer) || x.is_a?(Rational)
          xf = x.to_f
          next if f.nan?
          unless xf.finite?
            f = (xf.infinite? && f.infinite? && (xf < 0) != (f < 0)) ? Float::NAN : xf
            next
          end
          next if f.infinite?
          t = f + xf
          comp += (f.abs >= xf.abs) ? ((f - t) + xf) : ((xf - t) + f)
          f = t
        else
          fl = false; s = f + x                          # not a number: a plain sum from here (the compensation is dropped)
        end
      else
        s = s + x
      end
      nil
    end
    fl ? f + comp : s
  end
  # min/max: (), (n), { cmp }, (n) { cmp }.  n → the n smallest/largest as an Array.
  # Running min/max (not sort-based): honours a degenerate comparator block that
  # keeps the first element (CRuby semantics). The n form returns the n smallest/largest.
  def min(n = nil, &blk); n = __nmin_n(n) if n; return __nmin_stream(n, -1, &blk) if n && blk && is_a?(::Range) && __huge_int_range?; return to_a.min(n, &blk) if n; r = nil; f = true; __each_el { |x| if f; r = x; f = false; else; c = blk ? blk.call(x, r) : (x <=> r); ::Kernel.__cmperr(x, r) if c.nil?; r = x if c < 0; end }; r; end
  def max(n = nil, &blk); n = __nmin_n(n) if n; return __nmin_stream(n, 1, &blk) if n && blk && is_a?(::Range) && __huge_int_range?; return to_a.max(n, &blk) if n; r = nil; f = true; __each_el { |x| if f; r = x; f = false; else; c = blk ? blk.call(x, r) : (x <=> r); ::Kernel.__cmperr(x, r) if c.nil?; r = x if c > 0; end }; r; end
  # the 1-element form runs a running min/max so a tie keeps the element that
  # came first out of #each (a sort would hand back the last of the tie group).
  # min(n) / max(n) { cmp } over a huge Integer range: a port of CRuby's enum.c nmin_i / nmin_filter (4n buffer, quickselect), so the
  # comparison order, the survivors among ties and a breaking block all match
  private def __huge_int_range? = self.begin.is_a?(::Integer) && self.end.is_a?(::Integer) && self.end - self.begin > (1 << 20)
  private def __nmin_n(n)   # rb_nmin_run: NUM2LEN, then the negative check before anything is iterated
    unless ::Integer === n
      i = ::Integer.try_convert(n)   # #to_int (a BasicObject has no is_a? / nil?, so no method of n is called here)
      if i.nil?
        nm = n.equal?(nil) ? "nil" : n.equal?(true) ? "true" : n.equal?(false) ? "false" : ::Kernel.instance_method(:class).bind_call(n)
        raise TypeError, "no implicit conversion of #{nm} into Integer"
      end
      n = i
    end
    raise RangeError, "bignum too big to convert into 'long'" if n >= 2**63 || n < -2**63
    raise ArgumentError, "negative size (#{n})" if n < 0
    n
  end
  private def __nmin_cmp(blk, a, b)   # rb_cmpint of the block's result
    c = blk.call(a, b)
    ::Kernel.__cmperr(a, b) if c.nil?
    c.is_a?(::Integer) ? (c <=> 0) : (c > 0 ? 1 : (c < 0 ? -1 : 0))
  end
  private def __nmin_filter(buf, n, rev, blk)   # nmin_filter: leaves the n best in buf[0, n]; returns the limit (the last pivot)
    left = 0; right = buf.size - 1; store_index = 0
    while true
      pivot_index = left + (right - left) / 2
      num_pivots = 1
      buf[pivot_index], buf[right] = buf[right], buf[pivot_index]
      pivot_index = right
      store_index = left
      i = left
      while i <= right - num_pivots
        c = __nmin_cmp(blk, buf[i], buf[pivot_index])
        c = -c if rev
        if c == 0
          k = right - num_pivots
          buf[i], buf[k] = buf[k], buf[i]
          num_pivots += 1
          next
        end
        if c < 0
          buf[i], buf[store_index] = buf[store_index], buf[i]
          store_index += 1
        end
        i += 1
      end
      j = store_index
      i = right
      while right - num_pivots < i
        break if i <= j
        buf[j], buf[i] = buf[i], buf[j]
        j += 1
        i -= 1
      end
      break if store_index <= n && n <= store_index + num_pivots
      if n < store_index
        right = store_index - 1
      else
        left = store_index + num_pivots
      end
    end
    limit = buf[store_index]
    buf.slice!(n, buf.size - n)
    limit
  end
  private def __nmin_stream(n, dir, &blk)
    n = Kernel.__num2long(n)
    raise ArgumentError, "negative size (#{n})" if n < 0
    return [] if n == 0
    rev = dir > 0
    bufmax = n * 4
    buf = []; limit = nil; has_limit = false
    each do |x|
      if has_limit
        c = __nmin_cmp(blk, x, limit)
        c = -c if rev
        next if c >= 0
      end
      buf << x
      if buf.size == bufmax
        limit = __nmin_filter(buf, n, rev, blk); has_limit = true
      end
    end
    limit = __nmin_filter(buf, n, rev, blk) if buf.size > n
    buf = buf.sort(&blk)
    rev ? buf.reverse : buf
  end
  def min_by(n = nil, &blk); return __to_enum_sized(:min_by) unless blk; if n; n = __nmin_n(n); return n == 0 ? [] : __nby(n, :min_by, blk); end; return __by_extreme_fb(-1, blk) if blk.lambda?; __by_extreme(-1) { |x| yield(x) }; end
  def max_by(n = nil, &blk); return __to_enum_sized(:max_by) unless blk; if n; n = __nmin_n(n); return n == 0 ? [] : __nby(n, :max_by, blk); end; return __by_extreme_fb(1, blk) if blk.lambda?; __by_extreme(1) { |x| yield(x) }; end
  # min_by(n) / max_by(n): the keys are taken while #each runs (nmin_i calls the block there: a kept block still calls it), then Array's nmin port picks.
  private def __nby(n, meth, blk)
    xs = []; ks = []
    if blk.__send__(:__fb?) then __fb_each(blk) { |x, k| xs << x; ks << k }
    else __each_el { |x| xs << x; ks << blk.call(x) }
    end
    (0...xs.size).to_a.__send__(meth, n) { |i| ks[i] }.map! { |i| xs[i] }
  end
  private def __by_extreme_fb(want, blk)
    best = nil; bk = nil; f = true
    __fb_each(blk) { |x, k|
      if f
        best = x; bk = k; f = false
      else
        cmp = (k <=> bk)
        ::Kernel.__cmperr(k, bk) if cmp.nil?
        if (want > 0 ? cmp > 0 : cmp < 0); best = x; bk = k; end
      end
    }
    best
  end
  private def __by_extreme(want)
    best = nil; bk = nil; f = true
    __each_el { |x|
      k = yield(x)
      if f
        best = x; bk = k; f = false
      else
        cmp = (k <=> bk)
        ::Kernel.__cmperr(k, bk) if cmp.nil?
        if (want > 0 ? cmp > 0 : cmp < 0); best = x; bk = k; end
      end
    }
    best
  end
  def sort(&blk); entries.sort(&blk); end   # not #to_a: a Hash subclass's own #each decides (CRuby enum_sort)
  def sort_by(&blk)
    return __to_enum_sized(:sort_by) unless blk
    if blk.__send__(:__fb?)                                       # the keys, then the elements in key order
      xs = []; ks = []; __fb_each(blk) { |x, k| xs << x; ks << k }
      return (0...xs.size).to_a.sort_by! { |i| ks[i] }.map! { |i| xs[i] }
    end
    a = []; ks = []; __each_el { |x| a << x; ks << yield(x) }   # keys while #each runs (sort_by_i): a kept block still calls it
    (0...a.size).to_a.sort_by! { |i| ks[i] }.map! { |i| a[i] }
  end
  # all?/any?/none?/one? accept an optional pattern (uses pattern === x), else a block, else truthiness.
  def all?(*a, &blk); raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 0..1)" if a.size > 1; if a.size > 0; warn("given block not used", uplevel: 1) if blk; pt = a[0]; __each_el { |x| return false unless pt === x }; elsif blk; ok = true; each { |*ar| unless blk.call(*ar); ok = false; break; end }; return ok; else; __each_el { |x| return false unless x }; end; true; end
  def any?(*a, &blk); raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 0..1)" if a.size > 1; if a.size > 0; warn("given block not used", uplevel: 1) if blk; pt = a[0]; __each_el { |x| return true if pt === x }; elsif blk; hit = false; each { |*ar| if blk.call(*ar); hit = true; break; end }; return hit; else; __each_el { |x| return true if x }; end; false; end
  def none?(*a, &blk); raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 0..1)" if a.size > 1; if a.size > 0; warn("given block not used", uplevel: 1) if blk; pt = a[0]; __each_el { |x| return false if pt === x }; elsif blk; hit = false; each { |*ar| if blk.call(*ar); hit = true; break; end }; return !hit; else; __each_el { |x| return false if x }; end; true; end
  def one?(*a, &blk); raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 0..1)" if a.size > 1; n = 0; if a.size > 0; warn("given block not used", uplevel: 1) if blk; pt = a[0]; __each_el { |x| (n += 1; break if n > 1) if pt === x }; elsif blk; each { |*ar| (n += 1; break if n > 1) if blk.call(*ar) }; else; __each_el { |x| (n += 1; break if n > 1) if x }; end; n == 1; end
  private def __korb_cycle_count(n) = __as_int(n)
  def cycle(n = (no_n = true; nil), &blk)                           # delegate to Array#cycle (break handled there)
    # no block → Enumerator (each not called until iterated); its size is the
    # receiver's times n, or Infinity when cycling forever
    unless blk
      return to_enum(:cycle, *(no_n ? [] : [n])) { m = n.nil? ? nil : __korb_cycle_count(n)   # the count first, as enum_cycle_size
                                  s = respond_to?(:size) ? size : nil
                                  next nil if s.nil?
                                  next 0 if s == 0                 # nothing to cycle → 0, even forever
                                  m.nil? ? Float::INFINITY : s * (m < 0 ? 0 : m) }
    end
    ni = nil
    unless n.nil?
      ni = __korb_cycle_count(n)
      return nil if ni <= 0                                        # non-positive count → nil, without iterating
    end
    # the first pass yields straight off #each (CRuby only buffers as it goes;
    # a `break` in the block must stop before the source is drained)
    buf = []
    if blk.__send__(:__fb?)                                       # keep each yield's values: every pass hands them over the same way
      pb = blk.__send__(:__blockarg_proc)
      each { |*w| buf << w; __fbc(pb, blk, w); nil }
      return nil if buf.empty?
      if ni.nil? then loop { buf.each { |w| __fbc(pb, blk, w) } }
      else (ni - 1).times { buf.each { |w| __fbc(pb, blk, w) } }
      end
      return nil
    end
    __each_el { |x| buf << x; yield x }
    return nil if buf.empty?
    if ni.nil?
      loop { buf.each { |x| yield x } }
    else
      (ni - 1).times { buf.each { |x| yield x } }
    end
    nil
  end
  def each_with_object(o); return __to_enum_sized(:each_with_object, o) unless block_given?; __each_el { |x| yield x, o }; o; end
  def each_with_index(*args)
    return __to_enum_sized(:each_with_index, *args) unless block_given?
    i = 0
    if args.empty?
      __each_el { |x| yield x, i; i += 1 }
    else
      each(*args) { |*a| yield((a.size <= 1 ? a[0] : a), i); i += 1 }
    end
    self
  end
  def partition(&blk); return __to_enum_sized(:partition) unless blk; a = []; b = []; if blk.__send__(:__fb?); __fb_each(blk) { |e, v| (v ? a : b) << e }; return [a, b]; end; each { |*ar| e = ar.size <= 1 ? ar[0] : ar; if blk.call(e); a << e; else; b << e; end }; [a, b]; end
  def group_by(&blk); return __to_enum_sized(:group_by) unless blk; h = {}; if blk.__send__(:__fb?); __fb_each(blk) { |x, k| h[k] = [] unless h.key?(k); h[k] << x }; return h; end; each { |*a| x = a.size <= 1 ? a[0] : a; k = a.empty? ? yield : yield(x); h[k] = [] unless h.key?(k); h[k] << x; nil }; h; end   # CRuby: a no-value yield calls the block with no args
  def tally(*args); h = args.empty? ? {} : [].tally(*args); __each_el { |x| h[x] = (h.key?(x) ? h[x] : 0) + 1 }; h; end   # [].tally checks the argument as CRuby does, before #each
  # CRuby yields [key, elements] pairs from an Enumerator whose #size is nil.
  def chunk(&blk)
    unless blk            # CRuby: each(&b) on it is chunk(&b)
      src = self
      e = __to_enum_sized(:chunk)
      e.define_singleton_method(:each) { |&b| b ? src.chunk(&b) : self }
      return e
    end
    src = self
    Enumerator.new do |y|                                # runs on each iteration, as CRuby's (a bad key raises there)
      cur = nil; lastk = nil; f = true   # cur = the open chunk, yielded when the next one starts (an infinite source streams)
      src.__send__(:__each_el) { |x|
        k = blk.call(x)
        if k.nil? || :_separator.equal?(k); (y << cur; cur = nil) if cur; f = true; lastk = nil; next; end
        if k.is_a?(Symbol) && k.to_s.start_with?("_") && !:_alone.equal?(k)
          raise RuntimeError, "symbols beginning with an underscore are reserved"
        end
        if :_alone.equal?(k)
          y << cur if cur
          cur = [k, [x]]; f = true; lastk = nil
        elsif f || !(lastk.equal?(k) || lastk == k)   # rb_equal: identical objects (the same NaN) are equal
          y << cur if cur
          cur = [k, [x]]; f = false; lastk = k
        else
          cur[1] << x; lastk = k
        end
      }
      y << cur if cur
      nil                                                # CRuby's Enumerator#each answers nil (not the Yielder)
    end
  end
  # CRuby hands back an Enumerator of chunks, not an Array.
  def chunk_while(&b)
    raise ArgumentError, "tried to create Proc object without a block" unless b
    Enumerator.new do |y|
      cur = nil; f = true; prev = nil
      __each_el { |x| if f; cur = [x]; f = false; elsif b.call(prev, x); cur << x; else; y << cur; cur = [x]; end; prev = x }
      y << cur unless cur.nil?
      nil
    end
  end
  def slice_when(&b)
    raise ArgumentError, "tried to create Proc object without a block" unless b
    Enumerator.new do |y|
      cur = nil; f = true; prev = nil
      __each_el { |x| if f; cur = [x]; f = false; elsif b.call(prev, x); y << cur; cur = [x]; else; cur << x; end; prev = x }
      y << cur unless cur.nil?
      nil
    end
  end
  # slicebefore_ii / sliceafter_ii are C: pat === x sets the caller's $~ (CRuby keeps it only if that frame escaped, cruby-oddities #49)
  def slice_before(*pat, &b)
    __caller_backref()
    raise ArgumentError, "wrong number of arguments (given #{pat.size}, expected #{b ? 0 : 1})" if b ? !pat.empty? : pat.size != 1
    Enumerator.new do |y|
      cur = nil
      __each_el { |x| t = b ? b.call(x) : (pat[0].nil? ? nil.call(x) : (pat[0] === x)); if t && cur; y << cur; cur = [x]; elsif cur; cur << x; else; cur = [x]; end }
      y << cur if cur
      nil
    end
  end
  def slice_after(*pat, &b)
    __caller_backref()
    raise ArgumentError, "both pattern and block are given" if b && !pat.empty?
    raise ArgumentError, "wrong number of arguments (given #{pat.size}, expected 1)" if !b && pat.size != 1
    Enumerator.new do |y|
      cur = []
      __each_el { |x| cur << x; t = b ? b.call(x) : (pat[0] === x); if t; y << cur; cur = []; end }
      y << cur unless cur.empty?
      nil
    end
  end
  def take(n); n = __as_int(n); raise ArgumentError, "attempt to take negative size" if n < 0; return [] if n == 0; r = []; __each_el { |x| r << x; break if r.size >= n }; r; end
  def drop(n); n = __as_int(n); raise ArgumentError, "attempt to drop negative size" if n < 0; r = []; i = 0; __each_el { |x| r << x if i >= n; i += 1 }; r; end
  def take_while(&blk); return __to_enum_sized(:take_while) unless blk; r = []; each { |*ar| e = ar.size <= 1 ? ar[0] : ar; break unless blk.call(*ar); r << e }; r; end
  def drop_while(&blk); return __to_enum_sized(:drop_while) unless blk; return __fb_drop_while(blk) if blk.__send__(:__fb?); r = []; dropping = true; each { |*ar| e = ar.size <= 1 ? ar[0] : ar; dropping = false if dropping && !blk.call(e); r << e unless dropping }; r; end
  private def __fb_drop_while(blk)
    pb = blk.__send__(:__blockarg_proc); r = []; dropping = true
    each { |*w|
      e = w.size <= 1 ? w[0] : w
      dropping = false if dropping && !__fbc(pb, blk, w)
      r << e unless dropping
      nil
    }
    r
  end
  # one pass over each in pairs, as CRuby's minmax_i (never self's #min / #max: sequel's Dataset#min takes a column)
  def minmax(&blk)
    mn = mx = last = nil; pend = init = false
    __each_el do |x|
      if pend
        i = x; j = last; pend = false
        n = __mm_cmp(j, i, blk)
        if n == 0 then i = j elsif n < 0 then i, j = j, i end
        if init
          mn = i if __mm_cmp(i, mn, blk) < 0
          mx = j if __mm_cmp(j, mx, blk) > 0
        else
          mn = i; mx = j; init = true
        end
      else
        last = x; pend = true
      end
    end
    if pend
      if init
        mn = last if __mm_cmp(last, mn, blk) < 0
        mx = last if __mm_cmp(last, mx, blk) > 0
      else
        mn = mx = last
      end
    end
    [mn, mx]
  end
  private def __mm_cmp(a, b, blk); c = blk ? blk.call(a, b) : (a <=> b); ::Kernel.__cmperr(a, b) if c.nil?; c; end
  def minmax_by(&blk)
    return __to_enum_sized(:minmax_by) unless blk
    mn = mx = mnk = mxk = hx = hk = nil; f = true; held = false
    # elements go in pairs as enum.c minmax_by_i does (the order shows in the comparison error)
    upd = ->(lo, lok, hi, hik) {
      if f
        mn = lo; mnk = lok; mx = hi; mxk = hik; f = false
      else
        c = (lok <=> mnk); ::Kernel.__cmperr(lok, mnk) if c.nil?
        (mn = lo; mnk = lok) if c < 0
        c = (hik <=> mxk); ::Kernel.__cmperr(hik, mxk) if c.nil?
        (mx = hi; mxk = hik) if c > 0
      end
    }
    pb = blk.__send__(:__fb?) ? blk.__send__(:__blockarg_proc) : nil
    each { |*w|
      x = w.size <= 1 ? w[0] : w
      k = pb ? __fbc(pb, blk, w) : w.empty? ? yield : yield(x)   # the block runs once per element
      if held
        held = false
        c = (hk <=> k); ::Kernel.__cmperr(hk, k) if c.nil?
        if c == 0 then upd.(hx, hk, hx, hk)
        elsif c < 0 then upd.(hx, hk, x, k)
        else upd.(x, k, hx, hk)
        end
      else
        hx = x; hk = k; held = true
      end
    }
    upd.(hx, hk, hx, hk) if held
    [mn, mx]
  end
  def find_index(*v, &blk); raise ArgumentError, "wrong number of arguments (given #{v.size}, expected 1)" if v.size > 1; return __to_enum_sized(:find_index) if !blk && v.empty?; i = 0; if blk && v.empty?; idx = nil; each { |*ar| if blk.call(*ar); idx = i; break; end; i += 1 }; return idx; else; warn("given block not used", uplevel: 1) if blk; t = v[0]; __each_el { |x| return i if x == t; i += 1 }; end; nil; end
  def each_slice(n, &blk); n0 = n; n = __as_slice_n(n); raise ArgumentError, "invalid slice size" unless n > 0; return to_enum(:each_slice, n0) { (respond_to?(:size) && (z = size)) ? (z + n - 1) / n : nil } unless blk; size if respond_to?(:size, true); s = []; __each_el { |x| s << x; if s.size == n; yield s; s = []; end }; yield s unless s.empty?; self; end
  def each_cons(n, &blk); n0 = n; n = __as_slice_n(n); raise ArgumentError, "invalid size" unless n > 0; return to_enum(:each_cons, n0) { (respond_to?(:size) && (z = size)) ? (z >= n ? z - n + 1 : 0) : nil } unless blk; size if respond_to?(:size, true); buf = []; __each_el { |x| buf << x; if buf.size == n; yield buf.dup; buf.shift; end }; self; end
  def zip(*others, &blk)
    lists = []; iters = []                          # to_ary, else pull #each lazily with next (endless sources), else TypeError
    others.each_with_index do |o, k|
      if Kernel.__resp(o, :to_ary) && (a = o.to_ary) then lists[k] = a   # rb_check_array_type: nil falls through to #each
      elsif Kernel.__resp(o, :each) then iters[k] = o.to_enum(:each)
      else raise TypeError, "wrong argument type #{Kernel.__cls(o)} (must respond to :each)"
      end
    end
    r = []; i = 0
    __each_el do |x|
      row = [x]
      others.each_index do |k|
        if lists[k] then row << lists[k][i]
        elsif iters[k] then row << (begin; iters[k].next; rescue ::StopIteration; iters[k] = nil; nil; end)
        else row << nil end
      end
      r << row; i += 1
    end
    return r unless blk
    if blk.lambda? then pb = blk.__send__(:__blockarg_proc); r.each { |row| row.size == 1 ? blk.call(row[0]) : pb.call(row) } else r.each { |row| yield(row.size == 1 ? row[0] : row) } end   # enum_yield_array
    nil
  end
  def filter_map(&blk); return __to_enum_sized(:filter_map) unless blk; r = []; each { |*ar| v = blk.call(*ar); r << v if v }; r; end
  alias collect_concat flat_map
  def reverse_each(*args); return __to_enum_sized(:reverse_each, *args) unless block_given?; a = []; each(*args) { |*x| a << (x.size <= 1 ? x[0] : x) }; a.reverse.each { |x| yield x }; self; end
  def uniq; seen = {}; r = []; each { |*a| x = a.size <= 1 ? a[0] : a; k = block_given? ? yield(*a) : x; unless seen.key?(k); seen[k] = true; r << x; end; nil }; r; end   # CRuby: the block gets the yielded values spread (rb_yield_values2)
  def each_entry(*args, &blk)
    return __to_enum_sized(:each_entry, *args) unless blk
    if blk.lambda?
      pb = blk.__send__(:__blockarg_proc)
      each(*args) { |*w| w.size == 1 ? blk.call(w[0]) : __fbc(pb, blk, w); nil }
    elsif args.empty?
      __each_el { |x| yield x }
    else
      each(*args) { |*a| yield(a.size <= 1 ? a[0] : a) }
    end
    self
  end
  def compact; r = []; __each_el { |x| r << x unless x.nil? }; r; end
  private :__each_el, :__as_int   # koruby internals, not part of the public API
  # Range's builtins turn to these for an endless range, which they cannot make an array of; Enumerator's for a lambda block
  %i[select filter find_all reject partition group_by drop_while grep grep_v filter_map flat_map map collect find find_index each_slice each_cons each_with_index take_while take any? all? none? one? sum count sort_by min max minmax minmax_by uniq zip].each do |m|
    alias_method :"__enum_#{m}", m
    private :"__enum_#{m}"
  end
end

class Array
  # Array#to_h with a lambda block: rb_yield_force_blockarg
  private def __enum_to_h(&blk) = (pb = blk.__send__(:__blockarg_proc); to_h { |e| pb.call(e) })
end

# MatchData pattern-matching support.
class MatchData
  alias_method :initialize_copy, :initialize_copy
  private :initialize_copy

  alias_method :deconstruct, :captures
  __undef_new(self)   # CRuby undefines MatchData.new / .allocate: only a match makes one
  class << self; undef_method :allocate; end
end

# CRuby's are C: Refinement#import_methods refuses them
__korb_mark_native(Enumerable)
__korb_mark_native(Comparable)

class Range
  ENUM_TO_A__ = Enumerable.instance_method(:to_a)
  private_constant :ENUM_TO_A__
  # Range#to_a / #last(n) once Range#each is redefined (builtins/range.c): Enumerable's over that each, as CRuby's rb_call_super
  def __each_to_a = ENUM_TO_A__.bind_call(self)
  private :__each_to_a
  # Range#last(n) once #each is overridden: CRuby's rb_ary_last(rb_Array(range)), i.e. #to_ary then #to_a
  def __last_ary = Array(self)
  private :__last_ary
end
