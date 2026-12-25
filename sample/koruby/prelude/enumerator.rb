class Enumerator
  # Populated from C (#yield / #<<) the first time a generator runs; declared
  # here so `&yielder` and rescue clauses can name the class.
  class Yielder
    # Yielder.new { |*x| ... } built by hand (CRuby keeps it "for internal" use, but it works): the block
    # receives what #yield / #<< pass.  The C #yield / #<< (bound on the first generator run) do the same.
    def initialize(&blk)
      raise LocalJumpError, "no block given" unless blk
      @__blk = blk
    end
    def yield(*a)
      raise ArgumentError, "uninitialized yielder" unless @__blk
      @__blk.call(*a)
    end
    def <<(v)
      raise ArgumentError, "uninitialized yielder" unless @__blk
      @__blk.call(v)
      self
    end

    def to_proc
      y = self
      ->(*a) { y.yield(*a) }
    end

    # The collector tuple lives in @__c, which is koruby's own bookkeeping —
    # CRuby's Yielder has no instance variables, and a gem that inspects one
    # must not see ours.
    def instance_variables = []
    private def instance_variables_to_inspect = []
  end
end

class Enumerator
  # An Enumerator subclass written in Ruby (Enumerator::Chain / ::Product below,
  # or a user's) keeps its state in ivars, not in the C enumerator struct that
  # Enumerator's own #to_a / #map / #first / … read — reading that struct off a
  # plain object crashes.  In CRuby those methods are Enumerable's anyway (they
  # just drive #each), so hand every Ruby-defined subclass the Enumerable
  # implementations, inserted ahead of Enumerator's C ones.
  module EachDriven
    Enumerable.instance_methods(false).each do |m|
      define_method(m, Enumerable.instance_method(m))
    end
    # Enumerator's own iterators read the C enumerator struct as well, which a Ruby subclass lacks
    def with_index(offset = 0, &b)
      return to_enum(:with_index, offset) { size } unless b
      i = nil.equal?(offset) ? 0 : Kernel.__to_int(offset)
      each { |*x| r = b.call(x.size <= 1 ? x[0] : x, i); i += 1; r }
    end
    def with_object(memo, &b)
      return to_enum(:with_object, memo) { size } unless b
      each { |*x| b.call(x.size <= 1 ? x[0] : x, memo) }
      memo
    end
  end

  def self.inherited(sub)
    sub.include(EachDriven)
    super
  end
  private_class_method :inherited   # Class#inherited is private in CRuby

  def +(other)
    ch = Enumerator::Chain.new(self, other)
    (is_a?(Enumerator::Lazy) || Enumerator::Lazy === other) ? ch.lazy : ch   # a lazy chain stays lazy (CRuby's enum_plus / new_enum_chain); === because other may be a BasicObject
  end

  # Enumerator::Chain — the concatenation of several enumerables.
  class Chain < Enumerator
    def initialize(*enums)
      raise FrozenError, "can't modify frozen #{self.class}" if frozen?
      @__enums = enums
      @__pos = -1          # index last iterated; -1 = never iterated
      self
    end
    private :initialize

    def initialize_copy(other)
      return self if other.equal?(self)
      raise FrozenError, "can't modify frozen #{self.class}" if frozen?
      raise TypeError, "initialize_copy should take same class object" unless other.class == self.class
      oe = other.instance_variable_get(:@__enums)
      raise ArgumentError, "uninitialized chain" unless oe
      @__enums = oe
      @__pos = -1
      self
    end
    private :initialize_copy

    def each(&block)
      return to_enum(:each) { size } unless block
      raise ArgumentError, "uninitialized chain" unless @__enums
      @__enums.each_with_index do |e, i|
        @__pos = i unless frozen?        # a frozen chain still iterates (CRuby); it just cannot remember the position for #rewind
        e.each(&block)                   # the caller's block itself: a lambda stays a lambda (CRuby)
      end
      self
    end

    # Rewinds the constituents that have actually been iterated, in reverse
    # order, and only those that respond to #rewind.
    def rewind
      raise ArgumentError, "uninitialized chain" unless @__enums
      while @__pos >= 0 && @__pos < @__enums.size
        e = @__enums[@__pos]
        e.rewind if e.respond_to?(:rewind)
        @__pos -= 1
      end
      self
    end

    # The sum of the constituents' sizes, short-circuiting on the first nil or
    # infinite one (later constituents are not asked at all).
    def size
      raise ArgumentError, "uninitialized chain" unless @__enums
      total = 0
      @__enums.each do |e|
        return nil unless e.respond_to?(:size)
        s = e.size
        return s if s.nil? || (s.is_a?(Float) && s.infinite?)
        return nil unless s.is_a?(Integer)   # 2.5, "a": unknown (CRuby's enum_chain_total_size)
        total += s
      end
      total
    end

    def inspect
      return "#<#{self.class}: uninitialized>" unless @__enums
      return "#<#{self.class}: ...>" if @__inspecting
      @__inspecting = true
      begin
        "#<#{self.class}: [#{@__enums.map { |e| e.inspect }.join(', ')}]>"
      ensure
        @__inspecting = false
      end
    end
  end

  # Enumerator::Product — the Cartesian product of several enumerables.  The
  # last enumerable varies fastest.  Constituents are driven with #each_entry.
  class Product < Enumerator
    def initialize(*enums, **kw)
      raise ArgumentError, "unknown keyword#{'s' if kw.size > 1}: #{kw.keys.map(&:inspect).join(', ')}" unless kw.empty?
      raise FrozenError, "can't modify frozen #{self.class}" if frozen?
      @__enums = enums
      self
    end
    private :initialize

    def initialize_copy(other)
      return self if other.equal?(self)
      raise FrozenError, "can't modify frozen #{self.class}" if frozen?
      raise TypeError, "initialize_copy should take same class object" unless other.class == self.class
      oe = other.instance_variable_get(:@__enums)
      raise ArgumentError, "uninitialized product" unless oe
      @__enums = oe
      self
    end
    private :initialize_copy

    def each(&block)
      return to_enum(:each) { size } unless block
      raise ArgumentError, "uninitialized product" unless @__enums
      __each_from(0, [], block)
      self
    end

    def rewind
      raise ArgumentError, "uninitialized product" unless @__enums
      @__enums.each { |e| e.rewind if e.respond_to?(:rewind) }
      self
    end

    # The product of the constituents' sizes; nil unless every one of them
    # reports an Integer (or one reports Infinity, which wins).
    def size
      raise ArgumentError, "uninitialized product" unless @__enums
      sizes = @__enums.map do |e|
        s = e.respond_to?(:size) ? e.size : nil
        return 0 if s == 0                              # an empty factor makes the product empty, infinite or not
        s
      end
      total = 1
      sizes.each do |s|
        return s if s.nil? || (s.is_a?(Float) && s.infinite?)   # the first unknown / infinite factor answers (CRuby)
        return nil unless s.is_a?(Integer)                       # NaN, 1.0, :symbol …: unknown
        total *= s
      end
      total
    end

    def inspect
      return "#<#{self.class}: uninitialized>" unless @__enums
      return "#<#{self.class}: ...>" if @__inspecting
      @__inspecting = true
      begin
        "#<#{self.class}: [#{@__enums.map { |e| e.inspect }.join(', ')}]>"
      ensure
        @__inspecting = false
      end
    end

    private

    def __each_from(i, acc, block)
      if i == @__enums.size
        block.call(acc)
      else
        @__enums[i].each_entry { |x| __each_from(i + 1, acc + [x], block) }
      end
    end
  end

  # Enumerator.product(*enums) — an enumerator over the Cartesian product.
  def self.product(*enums, **kw, &block)
    raise ArgumentError, "unknown keyword#{kw.size > 1 ? 's' : ''}: #{kw.keys.map { |k| k.inspect }.join(', ')}" unless kw.empty?
    e = Product.new(*enums)
    return e unless block
    e.each { |c| block.call(c) }
    nil
  end
end

class Enumerator
  # What Enumerator.produce enumerates (CRuby's Enumerator::Producer: only #each, no #size).
  class Producer
    private def __setup(args, blk)
      @__args = args
      @__blk = blk
    end

    def each(&b)
      raise ArgumentError, "uninitialized producer" unless @__blk
      if @__args.empty?
        # CRuby rescues StopIteration around the first block.call only (a first(n) / take bound is a
        # throw, not StopIteration, so a rescue around the yield would not see it either)
        begin
          cur = @__blk.call(nil)
        rescue StopIteration => e
          return e.result
        end
      else
        cur = @__args[0]
      end
      loop do   # CRuby's producer_each returns the StopIteration's #result
        b.call(cur)
        cur = @__blk.call(cur)
      end
    end

    def instance_variables = []
    private def instance_variables_to_inspect = []
  end

  # Enumerator.produce(initial = nil) { |prev| ... } — an infinite enumerator of
  # initial, f(initial), f(f(initial)), …  With no initial the first value is
  # f(nil).  The block may raise StopIteration to terminate.
  def self.produce(*args, **opts, &block)
    raise ArgumentError, "no block given" unless block
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..1)" if args.size > 1   # rb_scan_args "01"
    size = opts.key?(:size) ? opts.delete(:size) : Float::INFINITY
    raise ArgumentError, "unknown keyword#{'s' if opts.size > 1}: #{opts.keys.map(&:inspect).join(', ')}" unless opts.empty?
    pr = Producer.allocate
    pr.__send__(:__setup, args, block)
    pr.to_enum(:each) { size.respond_to?(:call) ? size.call : size }
  end
end

class Enumerator
  # External iteration (next / peek) of a generator-backed Enumerator
  # (to_enum / Enumerator.new, mode 3/4).  Its `each` body is not restartable —
  # it may have side effects — so the C fallback of re-driving from the start to
  # cursor+1 silently loses values.  Drive it with a Fiber instead, suspending at
  # every yield.  A lazy chain (mode 1) goes the same way: its re-drive made each
  # #next O(n).  Eager (0) and cycle (2) enumerators index directly in C.
  alias_method :__c_next, :next
  private :__c_next
  alias_method :__c_peek, :peek
  private :__c_peek
  alias_method :__c_next_values, :next_values
  private :__c_next_values
  alias_method :__c_peek_values, :peek_values
  private :__c_peek_values
  alias_method :__c_rewind, :rewind
  private :__c_rewind

  def __c_ext? = (((m = __enum_mode) == 0 || m == 2 || (m == 3 && __live_c?)) && !@__ext_started)   # a feed moved it onto the Fiber
  private :__c_ext?, :__live_c?, :__live!, :__values_src?

  # external iteration changes the enumerator's state: a frozen one refuses (rb_check_frozen)
  private def __check_frozen_ext = (raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?)

  def next
    __check_frozen_ext
    return __c_next if __c_ext? && !@__ext_fed
    vals = __ext_next_values
    vals.size <= 1 ? vals[0] : vals
  end

  # peek hands back a copy: the caller may modify it without touching the lookahead (CRuby rb_ary_dup)
  def peek
    __check_frozen_ext
    if __c_ext?
      @__c_peeked = true   # dup refuses a started external iteration (peek leaves the cursor where it is)
      return __c_peek
    end
    vals = __ext_peek_values
    vals.size <= 1 ? vals[0] : vals.dup
  end

  def next_values
    __check_frozen_ext
    return __c_next_values if __c_ext?
    __ext_next_values
  end

  def peek_values
    __check_frozen_ext
    if __c_ext?
      @__c_peeked = true
      return __c_peek_values
    end
    __ext_peek_values.dup
  end

  def rewind
    @__ext_fiber = nil
    @__ext_started = false
    @__ext_buf = nil
    @__ext_have = false
    @__ext_done = false
    @__ext_feed = nil
    @__ext_fed = false
    @__c_peeked = false
    # CRuby rewinds the enclosed object too, when it knows how.
    @__src_recv.rewind if defined?(@__src_recv) && @__src_recv.respond_to?(:rewind)
    __c_rewind
  end

  # A copy runs its own external iteration: the Fiber and the value it has
  # buffered belong to the original (CRuby resets them in initialize_copy).
  def initialize_copy(other)
    return self if other.equal?(self)   # rb_obj_init_copy
    raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?
    raise TypeError, "initialize_copy should take same class object" unless other.class == self.class
    raise ArgumentError, "uninitialized enumerator" if other.__send__(:__enum_uninit?)
    raise TypeError, "can't copy execution context" if other.instance_variable_defined?(:@__ext_fiber) && other.instance_variable_get(:@__ext_fiber)&.alive?
    # the C external iteration (eager / cycle): started by next or peek, live until its StopIteration (CRuby's fiber)
    if other.__send__(:__c_ext?) && (other.__send__(:__enum_started?) || other.instance_variable_get(:@__c_peeked)) &&
       !other.instance_variable_get(:@__stop_exc)
      raise TypeError, "can't copy execution context"
    end
    %i[@__ext_fiber @__ext_started @__ext_fresh @__ext_buf @__ext_have
       @__ext_done @__ext_feed @__ext_fed @__c_peeked].each do |iv|
      remove_instance_variable(iv) if instance_variable_defined?(iv)
    end
    self
  end
  private :initialize_copy

  # The value the source's `yield` returns on the NEXT step.  Our external
  # iteration is a Fiber, so it is simply the next #resume argument.
  def feed(value)
    raise TypeError, "feed value already set" if @__ext_fed
    __c_to_fiber if __c_ext?
    @__ext_fed = true
    @__ext_feed = value
    nil
  end

  private

  # feed needs the Fiber's yield to return the value: replay what the C cursor already handed out
  def __c_to_fiber
    n = __enum_cursor
    __c_rewind
    n.times { __ext_next_values }
  end

  # The Fiber yields [args] for every element and returns nil when `each` ends,
  # so a nil resume value unambiguously means "exhausted".
  EXT_DONE__ = Object.new.freeze
  private_constant :EXT_DONE__
  def __ext_start
    @__ext_fiber = Fiber.new do
      r = each { |*args| Fiber.yield([args]) }
      [EXT_DONE__, r]                     # `each`'s own return value → StopIteration#result
    end
    @__ext_started = true
    @__ext_fresh = true
    @__ext_buf = nil
    @__ext_have = false
    @__ext_done = false
  end

  def __ext_peek_values
    __ext_start unless @__ext_started
    unless @__ext_have
      if @__ext_done
        @__ext_buf = nil
      else
        # The first resume only starts the source; the value fed before that is
        # delivered by the NEXT resume (that is the one the first `yield`
        # returns from), so it is not consumed here.
        fed = nil
        unless @__ext_fresh
          fed = @__ext_feed if @__ext_fed
          @__ext_fed = false
          @__ext_feed = nil
        end
        @__ext_fresh = false
        r = begin
              @__ext_fiber.resume(fed)
            rescue Exception
              @__ext_started = false     # the source blew up: the fiber is dead, so the next #next starts it over (CRuby)
              @__ext_fiber = nil
              raise
            end
        if r.nil? || (r.size == 2 && EXT_DONE__.equal?(r[0]))
          @__ext_done = true
          @__ext_buf = nil
          @__ext_result = r && r[1]
        else
          @__ext_buf = r[0]
        end
      end
      @__ext_have = true
    end
    if @__ext_buf.nil?
      e = StopIteration.new("iteration reached an end")
      e.instance_variable_set(:@__result, @__ext_result)
      first = @__stop_exc                  # the first one is the cause of the later ones (CRuby's stop_exc)
      raise e, cause: first if first
      @__stop_exc = e
      raise e
    end
    @__ext_buf
  end

  def __ext_next_values
    v = __ext_peek_values
    @__ext_have = false
    @__ext_buf = nil
    v
  end
end

class Enumerator
  # CRuby wraps `Enumerator.new`'s block in one of these.  koruby keeps the Proc
  # itself as the source, but the constant has to exist and #inspect has to name
  # it (a gem may match on the shape).
  # Enumerator.new's block in CRuby lives in one of these; koruby's own enumerators keep the Proc, but a
  # Generator built by hand works as CRuby's: #each calls it with a Yielder over the block (and args)
  class Generator
    include Enumerable
    def initialize(pr = (no_arg = true; nil), &blk)
      raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?
      if blk
        @__proc = blk
      else
        raise LocalJumpError, "no block given" if no_arg
        raise TypeError, "wrong argument type #{pr.class} (expected Proc)" unless pr.is_a?(Proc)
        @__proc = pr
      end
    end
    def initialize_copy(o)
      super
      pr = o.instance_variable_get(:@__proc)
      raise ArgumentError, "uninitialized generator" unless pr
      @__proc = pr
      self
    end
    # no block: the generator still runs (it may not yield); a yield then has nothing to call (CRuby's yielder_new)
    def each(*args, **kw, &blk) = (raise ArgumentError, "uninitialized generator" unless @__proc; @__proc).call(blk ? Yielder.new(&blk) : Yielder.new { |*| raise LocalJumpError, "no block given" }, *args, **kw)
    def instance_variables = []
    private def instance_variables_to_inspect = []
  end

  # CRuby names an enum_for/to_enum enumerator after what built it, arguments
  # and all ("#<Enumerator: #<OpenStruct a=1>:each_pair>").  The C printer only
  # knows the desc string a BUILTIN enumerator carries, so use the recorded
  # source when there is one.
  def inspect
    seen = (Thread.__current[:__enum_inspect] ||= {}.compare_by_identity)   # rb_exec_recursive
    return "#<#{self.class}: ...>" if seen[self]
    seen[self] = true
    begin
      __inspect_src
    ensure
      seen.delete(self)
    end
  end

  def __inspect_src
    if defined?(@__insp) then recv, meth, args = @__insp   # shown only (Lazy#to_enum): #each does not re-drive it
    elsif defined?(@__src_recv) then recv, meth, args = @__src_recv, @__src_meth, @__src_args
    else return __inspect_orig
    end
    rs = recv.inspect
    rs = "#<Enumerator: #{rs}:each>" if recv.instance_of?(Enumerator::Chain)   # CRuby's chain.each_slice(n) is over chain.each
    s = +"#<#{self.class}: #{rs}:#{meth}"
    if args && !args.empty?
      kw = args.last.is_a?(Hash) && !args.last.empty? && args.last.each_key.all?(Symbol) ? args.last : nil
      parts = (kw ? args[0...-1] : args).map(&:inspect)
      kw&.each { |k, v| parts << "#{k}: #{v}" }   # keywords as CRuby prints them (a value with #to_s)
      s << "(#{parts.join(', ')})"
    end
    s << ">"
  rescue NoMethodError
    __inspect_orig
  end
  private :__inspect_src

  # Remember what an enum_for/to_enum enumerator was built from, so
  # `enum.each(extra...)` can re-drive `receiver.meth(*args, *extra)` (CRuby).
  def __set_source(recv, meth, args)
    @__src_recv = recv
    @__src_meth = meth
    @__src_args = args
    self
  end
  private :__set_source

  def each(*extra, &block)
    return self if block.nil? && extra.empty?
    if !extra.empty? && defined?(@__src_recv)
      return @__src_recv.__send__(@__src_meth, *@__src_args, *extra, &block) if block
      recv, meth, args = @__src_recv, @__src_meth, @__src_args + extra
      return Enumerator.new { |y| recv.__send__(meth, *args) { |*vs| y << (vs.size <= 1 ? vs[0] : vs) } }
    end
    # Re-drive the source method with the caller's own block, like CRuby: the
    # generator would wrap it in a |*vs| forwarder, and the source would then see
    # arity -1 instead of the block's real arity (Set#divide branches on it).
    return @__src_recv.__send__(@__src_meth, *@__src_args, &block) if block && defined?(@__src_recv)
    raise ArgumentError, "wrong number of arguments (given #{extra.size}, expected 0)" if block && !extra.empty? && __enum_mode == 0   # a builtin each takes none
    return __each_orig(&block) if block
    self
  end
end

class Enumerator
  # the lazy of a values-holding Enumerator (3.times) remembers it, so #each { } re-drives the source like CRuby
  alias_method :__lazy_c, :lazy
  private :__lazy_c
  def lazy
    l = __lazy_c
    l.instance_variable_set(:@__lazy_src_enum, self) if !l.equal?(self) && l.class == Enumerator::Lazy && __enum_mode == 0
    if !l.equal?(self) && l.class == Enumerator::Lazy && __enum_mode != 0   # lazyenum_size: the enumerator's own size (cycle / each_entry / generator)
      src = self
      l.instance_variable_set(:@__lazy_size, -> { src.size })
    end
    l
  end
end

class Enumerator::Lazy
  # koruby's Enumerator.new fast path would take the block for a plain generator
  # (called with just the yielder); Lazy.new's block is a TRANSFORM handed the
  # yielder plus each value of `receiver`.  Fold the pair into one generator and
  # take its #lazy so the result really is a deferred lazy enumerator.
  def self.new(receiver, size = nil, &block)
    raise ArgumentError, "tried to call lazy new without a block" unless block
    e = Enumerator.new { |y| receiver.each { |*values| block.call(y, *values) } }.lazy
    e.send(:__set_size, size) if size.is_a?(Integer)   # derived lazies inherit this C-level size
    e.instance_variable_set(:@__lazy_size, size)
    e
  end

  # Lazy#initialize(receiver[, size]) { |yielder, *values| ... } — the block is a
  # TRANSFORM: it is handed a yielder plus each source value and decides what to
  # emit.  koruby's lazy enumerators are generator-backed, so fold the pair into
  # one generator block and hand it to Enumerator#initialize.
  def initialize(receiver, size = nil, &block)
    raise ArgumentError, "tried to call lazy new without a block" unless block
    raise FrozenError.new("can't modify frozen #{self.class}", receiver: self) if frozen?
    @__lazy_size = size
    super() do |y|
      receiver.each { |*values| block.call(y, *values) }
    end
    self
  end
  private :initialize

  # `obj.lazy.each(*args)`: obj's #each with those arguments (CRuby appends them to the source call)
  def each(*extra, &blk)
    return @__lazy_src_enum.each(&blk) if blk && extra.empty? && defined?(@__lazy_src_enum)   # `3.times.lazy.each {}` is 3 (the source's own return)
    raise ArgumentError, "wrong number of arguments (given #{extra.size}, expected 0)" if !extra.empty? && !defined?(@__lazy_src) && defined?(@__lazy_builtin)   # Range lazy (no @__lazy_src): Range#each takes none
    return super if extra.empty? || !defined?(@__lazy_src)
    src = @__lazy_src
    e = Enumerator.new { |y| src.each(*extra) { |*vs| y.yield(*vs) } }
    blk ? e.each(&blk) : e.lazy
  end

  # Only a Lazy built through #initialize carries an explicit size; every
  # derived lazy keeps the builtin behaviour.
  def size
    return super unless defined?(@__lazy_size)
    @__lazy_size.is_a?(Proc) ? @__lazy_size.call : @__lazy_size
  end

  # #eager — 以降を非 lazy に戻す (列挙内容は同じ)。koruby の lazy は
  # Enumerator の mode で表すので、eager な Enumerator を作り直す。
  def eager
    src = self
    ::Kernel.instance_method(:to_enum).bind_call(src, :each) { src.size }   # #inspect shows the Lazy (CRuby)
  end
end

class Enumerator::Lazy
  # CRuby defines the whole lazy op set directly on Lazy (that is what
  # Lazy.instance_methods(false) reports, and why Lazy#grep takes exactly one
  # argument).  koruby registers them on Enumerator, so re-expose them here as
  # forwarding wrappers — one extra frame per *chain build*, not per element.
  # an alias's chain shows the name it was called by (#inspect): Enumerator has an entry per name
  def map(&blk) = __callee__ == :map ? super(&blk) : ::Enumerator.instance_method(__callee__).bind_call(self, &blk)
  alias collect map                          # CRuby: the same UnboundMethod, not a copy
  def select(&blk) = __callee__ == :select ? super(&blk) : ::Enumerator.instance_method(__callee__).bind_call(self, &blk)
  alias filter select
  alias find_all select
  def reject(&blk) = super(&blk)
  def filter_map(&blk) = super(&blk)
  def take_while(&blk) = super(&blk)
  def drop_while(&blk) = super(&blk)
  # The C op-chain fans an Array block result out one level, but the GENERATOR
  # path applies ops one-value-at-a-time and cannot emit more than one — so a
  # generator-backed lazy (`obj.lazy` on a user Enumerable, `Enumerator.new {}`)
  # dropped the fanout entirely.  Stream it here instead; the chain is built
  # once, so this costs a frame per chain, not per element.
  def flat_map(&blk)
    raise ArgumentError, "tried to call lazy flat_map without a block" unless blk
    # CRuby flattens an Array, and anything that answers BOTH #each and #force
    # (i.e. another lazy); everything else is one element.
    __lazy_gen(nil, [__callee__]) do |y|
      each do |*vs|
        x = vs[0]
        r = vs.size > 1 ? blk.call(*vs) : y.__send__(:__multi?, x) ? blk.call(*x) : blk.call(x)   # a multi-value yield reaches the block spread; a packed [v, i] (with_index) reaches the block spread (CRuby)
        # koruby registers the lazy ops on Enumerator itself, so a PLAIN
        # Enumerator answers #force too — CRuby's duck test would wrongly
        # flatten it (the spec keeps `each_char` elements whole).
        if r.is_a?(Array) ||
           (r.respond_to?(:each) && r.respond_to?(:force) && !r.instance_of?(::Enumerator))
          r.each { |e| y << e; e }   # a kept #each block answers the value (lazy_flat_map_i)
        elsif (ra = Array.try_convert(r))       # CRuby's rb_check_array_type: #to_ary
          ra.each { |e| y << e }
        else
          y << r
        end
      end
      nil
    end
  end
  alias collect_concat flat_map
  def uniq(&blk) = super(&blk)
  def compact = super
  def take(n)
    raise ArgumentError, "attempt to take negative size" if Integer === n && n < 0 && n >= -2**63   # past a long: super's NUM2LONG RangeError
    super
  end
  def drop(n) = super
  # tap_each { |x| ... } — run the block on each element as it streams past, passing it on unchanged
  def tap_each(&blk)
    raise ArgumentError, "tried to call lazy tap_each without a block" unless blk
    src = self
    __lazy_gen do |y|
      src.each do |*vs|
        blk.call(vs.size <= 1 ? vs[0] : vs)
        y.yield(*vs)
      end
    end
  end
  def grep(pattern, &blk) = super(pattern, &blk)
  def grep_v(pattern, &blk) = super(pattern, &blk)
  def force(*args)   # args go to each (CRuby: lazy_to_a passes them on)
    __force(*args)
  end
  def lazy = self

  # Operations koruby's C op-chain does not model are built as generator-backed
  # lazy enumerators: the source is streamed (Lazy#each yields as it produces),
  # so an infinite source still terminates on `break`.
  def __lazy_gen(size = nil, show = nil, &gen)   # show: [:op, args...] for #inspect
    e = Enumerator.new(&gen).lazy
    e.instance_variable_set(:@__lazy_size, size)
    e.__send__(:__lazy_show, [:__lazy_op, self, *show]) if show
    e
  end
  private :__lazy_gen

  def chunk(&b)
    unless b                            # CRuby: block-less #chunk is an enumerator whose each(&b) is chunk(&b)
      src = self
      e = to_enum(:chunk) { src.size }.lazy
      e.define_singleton_method(:each) { |&blk| blk ? src.chunk(&blk) : self }
      return e
    end
    src = self
    __lazy_gen do |y|
      cur = nil; key = nil; started = false
      src.each do |*__vs|
        x = __vs.size <= 1 ? __vs[0] : __vs
        k = b.call(x)
        if k.nil? || :_separator.equal?(k)   # drops the element and closes the chunk
          y << [key, cur] if started
          started = false
        elsif :_alone.equal?(k)              # a chunk of its own
          y << [key, cur] if started
          y << [:_alone, [x]]
          started = false
        elsif k.is_a?(Symbol) && k.start_with?("_")
          raise RuntimeError, "symbols beginning with an underscore are reserved"
        elsif !started then cur = [x]; key = k; started = true
        elsif key.equal?(k) || key == k then cur << x   # rb_equal(prev, k): the previous key is the receiver
        else y << [key, cur]; cur = [x]; key = k
        end
      end
      y << [key, cur] if started
      nil   # a derived lazy's #each { } gives nil (CRuby)
    end
  end

  def chunk_while(&b)
    raise ArgumentError, "tried to create Proc object without a block" unless b
    src = self
    __lazy_gen do |y|
      cur = nil; prev = nil; started = false
      src.each do |*__vs|
        x = __vs.size <= 1 ? __vs[0] : __vs
        if !started then cur = [x]; started = true
        elsif b.call(prev, x) then cur << x
        else y << cur; cur = [x]
        end
        prev = x
      end
      y << cur if started
      nil
    end
  end

  def slice_when(&b)
    raise ArgumentError, "tried to create Proc object without a block" unless b
    src = self
    __lazy_gen do |y|
      cur = nil; prev = nil; started = false
      src.each do |*__vs|
        x = __vs.size <= 1 ? __vs[0] : __vs
        if !started then cur = [x]; started = true
        elsif b.call(prev, x) then y << cur; cur = [x]
        else cur << x
        end
        prev = x
      end
      y << cur if started
      nil
    end
  end

  def slice_before(*pat, &b)
    __caller_backref()
    raise ArgumentError, "wrong number of arguments (given #{pat.size}, expected #{b ? 0 : 1})" if b ? !pat.empty? : pat.size != 1
    src = self
    __lazy_gen do |y|
      cur = nil
      src.each do |*__vs|
        x = __vs.size <= 1 ? __vs[0] : __vs
        hit = b ? b.call(x) : (pat[0].nil? ? nil.call(x) : pat[0] === x)   # CRuby treats a nil pattern as "no pattern" and calls the (absent) block
        if cur.nil? then cur = [x]
        elsif hit then y << cur; cur = [x]
        else cur << x
        end
      end
      y << cur unless cur.nil?
      nil
    end
  end

  def slice_after(*pat, &b)
    __caller_backref()
    raise ArgumentError, "both pattern and block are given" if b && !pat.empty?
    raise ArgumentError, "wrong number of arguments (given #{pat.size}, expected 1)" if !b && pat.size != 1
    src = self
    __lazy_gen do |y|
      cur = nil
      src.each do |*__vs|
        x = __vs.size <= 1 ? __vs[0] : __vs
        cur = [] if cur.nil?
        cur << x
        if b ? b.call(x) : pat[0] === x then y << cur; cur = nil end
      end
      y << cur unless cur.nil?
      nil
    end
  end

  def zip(*others, &b)
    return __enum_zip(*others, &b) if b      # with a block it is Enumerable#zip: eager, returns nil (CRuby)
    dup                                      # CRuby's lazy_add_method dups first: a started external iteration refuses (TypeError)
    # Only something with no way to iterate falls back to the eager
    # Enumerable#zip; an Enumerable argument is pulled lazily, one value per
    # row, so an infinite source still works.
    unless others.all? { |o| Array === o || Kernel.__resp(o, :to_ary) || Kernel.__resp(o, :each) }
      return super
    end
    lists = others.map { |o| o.is_a?(Array) ? o : (o.respond_to?(:to_ary) ? o.to_ary : nil) }
    src = self
    z = __lazy_gen(-> { src.size }, [:zip, *others.each_index.map { |k| lists[k] || others[k] }]) do |y|   # #inspect shows a to_ary result, as CRuby's converted args   # asked when wanted: #size may have to run the source
      iters = others.each_with_index.map { |o, k| lists[k] ? nil : o.to_enum(:each) }
      i = 0
      src.each do |*__vs|
        x = __vs.size <= 1 ? __vs[0] : __vs
        row = [x]
        others.each_index do |k|
          row << if lists[k]
                   lists[k][i]
                 else
                   begin
                     iters[k].next
                   rescue StopIteration
                     nil
                   end
                 end
        end
        y << row
        i += 1
      end
      nil
    end
    b ? z.map(&b) : z
  end

  # An Enumerable method that answers an enumerator answers a *Lazy* one on a
  # Lazy receiver (CRuby routes it through #to_enum, which Lazy overrides).
  # koruby's Enumerable builds a plain Enumerator, so re-wrap the streaming form.
  # The block forms are spelled out rather than `super`: Enumerator's C
  # #each_slice / #each_cons force the receiver into an Array first, which an
  # infinite lazy source cannot survive.
  def each_slice(n, &b)
    n = __as_int(n)
    raise ArgumentError, "invalid slice size" unless n > 0
    unless b
      src = self
      sz = lambda do                            # CRuby's enum_each_slice_size
        z = src.size
        z.nil? || (z.is_a?(Float) && z.infinite?) ? z : (z + n - 1) / n
      end
      return __lazy_gen(sz, [:each_slice, n]) { |y| src.each_slice(n) { |s| y << s } }
    end
    s = []
    each { |*vs| s << (vs.size <= 1 ? vs[0] : vs); (b.call(s); s = []) if s.size == n }
    b.call(s) unless s.empty?
    self
  end
  def each_cons(n, &b)
    n = __as_int(n)
    raise ArgumentError, "invalid size" unless n > 0
    unless b
      src = self
      sz = lambda do                            # CRuby's enum_each_cons_size
        z = src.size
        z.nil? || (z.is_a?(Float) && z.infinite?) ? z : (z - n + 1 > 0 ? z - n + 1 : 0)
      end
      return __lazy_gen(sz, [:each_cons, n]) { |y| src.each_cons(n) { |x| y << x } }
    end
    buf = []
    each { |*vs| buf << (vs.size <= 1 ? vs[0] : vs); (b.call(buf.dup); buf.shift) if buf.size == n }
    self
  end
  def each_entry(*args, &b)
    return super if b
    src = self
    __lazy_gen(-> { src.size }, [:each_entry, *args]) { |y| src.each_entry(*args) { |x| y << x } }
  end
  def each_with_object(o, &b)
    return super if b
    src = self
    __lazy_gen(-> { src.size }, [:each_with_object, o]) { |y| src.each_with_object(o) { |x, m| y << [x, m] } }
  end
  def with_object(o, &b)
    return super if b
    src = self
    __lazy_gen(-> { src.size }, [:with_object, o]) { |y| src.with_object(o) { |x, m| y << [x, m] } }
  end
  # no block: a Lazy over the receiver (the C versions force the elements into an Array first)
  def group_by(&b) = b ? super : to_enum(:group_by) { size }
  def partition(&b) = b ? super : to_enum(:partition) { size }
  def find_index(*args, &b) = (b || !args.empty?) ? super : to_enum(:find_index)
  # lazy_with_index: the value and its index go on as one [v, i]; with a block,
  # the block sees each pair and the value passes through unchanged
  def with_index(offset = 0, &b) = __lazy_with_index(:with_index, offset, &b)
  private def __lazy_with_index(name, offset, &b)
    dup   # a started external iteration refuses to be extended (CRuby: TypeError "can't copy execution context")
    off = nil.equal?(offset) ? 0 : offset   # CRuby keeps the raw offset for the first pair and converts (NUM2LONG) only to count on
    src = self
    __lazy_gen(-> { src.size }, [name, offset]) do |y|
      i = off
      src.each do |*vs|
        v = vs.size <= 1 ? vs[0] : vs
        if b
          b.call(v, i)
          y.yield(*vs)
        else
          y.__send__(:__packed, v, i)   # CRuby's packed memo: a 2-param lambda downstream takes it apart, #each sees [v, i]
        end
        n = __wi_offset(i)
        raise RangeError, "bignum too big to convert into 'long'" if n >= 2**63 || n < -2**63
        i = n + 1
      end
      nil   # a derived lazy's #each { } gives nil (CRuby), not the source's value
    end
  end
  def each_with_index(&b)   # chained as each_with_index(0) (#inspect); with a block it is eager and returns what #each returns (CRuby)
    return __lazy_with_index(:each_with_index, 0) unless b
    i = 0
    each { |*vs| r = b.call(vs.size <= 1 ? vs[0] : vs, i); i += 1; r }   # the block's value goes back to the source's each (CRuby), not the counter
  end

  def cycle(n = nil, &b)
    return super if b
    src = self
    sz = lambda do                              # CRuby's enum_cycle_size
      unless n.nil?                             # NUM2LONG(n) comes before the size
        raise TypeError, "no implicit conversion of #{Kernel.__cname(n)} into Integer" unless n.respond_to?(:to_int)
        m = n.to_int
      end
      s = src.size
      next s if s.nil? || s == 0
      next Float::INFINITY if n.nil?
      m <= 0 ? 0 : s * m
    end
    __lazy_gen(sz, n.nil? ? [:cycle] : [:cycle, n]) { |y| src.cycle(n) { |x| y << x } }
  end

  # CRuby's lazy_use_super_method: for the lazy op set, #to_enum drives the
  # EAGER Enumerable version (Lazy#map would only build another chain and never
  # feed the yielder).  The Enumerable ones stream through #each, so an infinite
  # source still terminates when the consumer breaks.
  LAZY_SUPER_OPS__ = %i[map collect flat_map collect_concat select find_all filter filter_map reject grep grep_v
                        zip take take_while drop drop_while uniq with_index each_with_index].freeze
  private_constant :LAZY_SUPER_OPS__
  LAZY_SUPER_OPS__.each do |m|   # CRuby's private Lazy#_enumerable_<meth>: the eager Enumerable one
    um = m == :with_index ? Enumerator.instance_method(:with_index) : Enumerable.instance_method(m)
    define_method(:"_enumerable_#{m}", um)
    private :"_enumerable_#{m}"
  end
  def to_enum(meth = :each, *args, &sz)
    unless meth.is_a?(Symbol)   # CRuby takes a String or a #to_str object as the name (rb_check_id)
      s = meth.is_a?(String) ? meth : (meth.respond_to?(:to_str) ? meth.to_str : nil)
      raise TypeError, "#{meth.inspect} is not a symbol nor a string" unless s.is_a?(String)
      meth = s.to_sym
    end
    e = __lazy_to_enum(meth, *args, &sz)
    e.instance_variable_set(:@__insp, [self, LAZY_SUPER_OPS__.include?(meth) ? :"_enumerable_#{meth}" : meth, args])   # #inspect (CRuby lazy_to_enum)
    e
  end
  private def __lazy_to_enum(meth, *args, &sz)
    src = self
    case meth
    when :map, :collect, :flat_map, :collect_concat, :select, :find_all, :filter,
         :filter_map, :reject, :grep, :grep_v, :zip, :take, :take_while, :drop,
         :drop_while, :uniq
      m = Enumerable.instance_method(meth).bind(src)
      __lazy_gen(sz) { |y| m.call(*args) { |*vs| y.yield(vs.size <= 1 ? vs[0] : vs) } }   # yield: the block's value back (CRuby)
    when :with_index, :each_with_index
      off = (meth == :with_index && !args.empty? && args[0]) ? args[0] : 0
      __lazy_gen(sz) { |y| i = off; src.each { |*vs| r = y.yield((vs.size <= 1 ? vs[0] : vs), i); i += 1; r } }
    else
      __lazy_gen(sz) { |y| src.__send__(meth, *args) { |*vs| y.yield(vs.size <= 1 ? vs[0] : vs) } }
    end
  end
  alias enum_for to_enum   # a real alias: #method(:enum_for) == #method(:to_enum)
end

class Enumerator
  # #with_index re-drives the *source method* with an index-wrapping block and
  # returns that method's own value: ary.delete_if.with_index deletes, and
  # ary.select.with_index returns the selection (CRuby).  Only enumerators that
  # remember their source can do this; the rest keep the C behaviour (re-drive
  # the materialized values).
  alias_method :__with_index_c, :with_index
  private :__with_index_c

  private def __wi_offset(off)
    return 0 if off.nil?
    return off if off.is_a?(Integer)
    return off.to_i if off.is_a?(Float)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(off)} into Integer" unless off.respond_to?(:to_int)
    n = off.to_int
    unless n.is_a?(Integer)
      raise TypeError, "can't convert #{off.class} into Integer (#{off.class}#to_int gives #{n.nil? || n == true || n == false ? n.inspect : n.class})"
    end
    n
  end

  def with_index(offset = (wi_omit = true; 0), &blk)
    if !blk && __enum_mode != 2
      # an each-like builtin enumerator stays in C: a to_enum one puts prelude frames between C #map and a
      # refined block, which then loses its refinements (todo: the general case is still open)
      if __enum_mode == 0 && __enum_op == 6 && !defined?(@__src_recv) && (nil.equal?(offset) || (Integer === offset && offset.between?(-(1 << 61), (1 << 61))))
        return __live!(to_enum(:with_index, *(wi_omit ? [] : [offset])) { size }) if __values_src?   # an Array's each: C reads the Array as it runs (korb_enum_live_drive)
        e = __with_index_c(offset)
        e.instance_variable_set(:@__insp, [self, :with_index, wi_omit ? [] : [offset]])
        return e
      end
      # CRuby converts the offset only when there is a block: the blockless enumerator converts it as it runs
      return to_enum(:with_index, *(wi_omit ? [] : [offset])) { size }
    end
    i = __wi_offset(offset)
    if __enum_mode == 3                             # plain generator (may be infinite): stream, never force it
      return to_enum(:with_index, *(wi_omit ? [] : [offset])) { size } unless blk
      return each { |*vs| r = blk.call(vs.size <= 1 ? vs[0] : vs, i); i += 1; r }
    end
    if __enum_mode == 2                             # `ary.cycle.with_index` is infinite: stream it
      src = self
      return Enumerator.new(Float::INFINITY) { |y| src.each { |v| y.yield(v, i); i += 1 } } unless blk
      src.each { |v| blk.call(v, i); i += 1 }       # runs until the block breaks
    end
    unless i.between?(-(1 << 61), (1 << 61))      # past a Fixnum: count in Ruby
      return to_enum(:with_index, *(wi_omit ? [] : [offset])) { size } unless blk
      src = defined?(@__src_recv) ? @__src_recv.to_enum(@__src_meth, *@__src_args) : self
      return src.each { |*vs| r = blk.call(vs.size <= 1 ? vs[0] : vs, i); i += 1; r }
    end
    if defined?(@__src_recv)
      return @__src_recv.__send__(@__src_meth, *@__src_args) { |*vs|
        r = blk.call(vs.size <= 1 ? vs[0] : vs, i)
        i += 1
        r
      }
    end
    __with_index_c(i, &blk)
  end

  def each_with_index(&blk)
    unless blk
      if __enum_mode == 0 && __enum_op == 6 && !defined?(@__src_recv)   # stays in C like with_index: keeps a refined block's refinements
        e = __with_index_c(0)
        e.instance_variable_set(:@__insp, [self, :each_with_index, []])
        return e
      end
      return to_enum(:each_with_index) { size }
    end
    with_index(0, &blk)
  end

  # each_slice / each_cons force the receiver into an Array in C; a plain generator
  # (Enumerator.new / produce) may be infinite, so stream it.
  alias_method :__each_slice_c, :each_slice
  alias_method :__each_cons_c, :each_cons
  private :__each_slice_c, :__each_cons_c
  def each_slice(n, &b)
    return __each_slice_c(n, &b) unless (m = __enum_mode) == 3 || m == 2   # a generator or a cycle may be infinite
    n = __as_slice_n(n)
    raise ArgumentError, "invalid slice size" unless n > 0
    return to_enum(:each_slice, n) { (s = size).is_a?(Integer) ? (s + n - 1) / n : s } unless b
    s = []
    each { |*vs| s << (vs.size <= 1 ? vs[0] : vs); if s.size == n then r = b.call(s); s = []; r end }   # yield's value: the block's on a full slice, else nil (each_slice_i)
    b.call(s) unless s.empty?
    self
  end
  def each_cons(n, &b)
    return __each_cons_c(n, &b) unless (m = __enum_mode) == 3 || m == 2   # a generator or a cycle may be infinite
    n = __as_slice_n(n)
    raise ArgumentError, "invalid size" unless n > 0
    return to_enum(:each_cons, n) { (s = size).is_a?(Integer) ? [s - n + 1, 0].max : s } unless b
    buf = []
    each { |*vs| buf << (vs.size <= 1 ? vs[0] : vs); if buf.size == n then r = b.call(buf.dup); buf.shift; r end }   # same as each_cons_i
    self
  end

  # with_object the same way: the block's value goes back to the source method
  # (ary.delete_if.with_object(seen) { ... } deletes), and the memo is returned.
  alias_method :__with_object_c, :with_object
  private :__with_object_c
  def with_object(memo, &blk)
    return to_enum(__callee__, memo) { size } unless blk        # named as called, with its memo (CRuby's inspect)
    return __with_object_c(memo, &blk) unless defined?(@__src_recv)
    @__src_recv.__send__(@__src_meth, *@__src_args) { |*vs| blk.call(vs.size <= 1 ? vs[0] : vs, memo) }
    memo
  end
  alias_method :each_with_object, :with_object
end

# ArithmeticSequence is only ever produced by Numeric#step / Range#step /
# Range#% — CRuby gives it neither an allocator nor .new.
class Enumerator::ArithmeticSequence
  # Enumerator's own iterators (CRuby's ArithmeticSequence is an Enumerator subclass)
  def with_index(offset = 0, &b)
    return to_enum(:with_index, offset) { size } unless b
    offset = nil.equal?(offset) ? 0 : Integer(offset)
    each_with_index { |x, i| b.call(x, i + offset) }
    self
  end
  def with_object(memo, &b)
    return to_enum(:with_object, memo) { size } unless b
    each { |x| b.call(x, memo) }
    memo
  end
  class << self
    def new(*); raise NoMethodError, "undefined method 'new' for class Enumerator::ArithmeticSequence"; end
    def allocate; raise TypeError, "allocator undefined for Enumerator::ArithmeticSequence"; end
  end
  # no allocator (CRuby): Kernel#dup / clone raise TypeError in C (korb_obj_copy_impl)
  # Two sequences are equal when all four parameters match (CRuby's arith_seq_eq).
  def ==(other)
    Enumerator::ArithmeticSequence === other &&
      self.begin == other.begin && self.end == other.end &&
      step == other.step && exclude_end? == other.exclude_end?
  end
  alias eql? ==
  # The four parameters only: Object#hash on the class is address-derived and
  # the moving GC makes it unstable across calls.
  def hash
    [self.begin, self.end, step, exclude_end?].hash
  end

  # External iteration (CRuby's ArithmeticSequence is an Enumerator; here it is
  # not, so delegate to a per-sequence Enumerator over #each)
  def next = __ext_enum.next
  def peek = __ext_enum.peek
  def next_values = __ext_enum.next_values
  def peek_values = __ext_enum.peek_values
  def feed(value) = __ext_enum.feed(value)
  def rewind = (@__ext_enum = nil; self)   # not Enumerator#rewind: that rewinds its source = self
  private def __ext_enum = (raise(FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self)) if frozen?; @__ext_enum ||= to_enum(:each))   # external iteration changes state: a frozen one refuses (CRuby)

  # Rational / BigDecimal / other Numeric components (the C side does Integer and
  # Float): element k is begin + k * step, exact for exact types (CRuby's generic path)
  private def __generic_parts
    b, e, s = self.begin, self.end, step
    unless b.is_a?(Numeric) && s.is_a?(Numeric) && (e.nil? || e.is_a?(Numeric))
      raise TypeError, "step requires numeric arguments"
    end
    raise ArgumentError, "step can't be 0" if s == 0
    [b, e, s]
  end
  private def __generic_in?(v, e, s)
    return true if e.nil?
    if s > 0 then exclude_end? ? v < e : v <= e
    else exclude_end? ? v > e : v >= e
    end
  end
  # arith_seq_each / arith_seq_first with a user-defined Numeric operand: the operands' own
  # operators in CRuby's order (num_minus, num_idiv, num_mul, num_plus, NUM_GE = rb_num_coerce_relop)
  private def __u_relop(x, y, op)
    ary = y.coerce(x)
    raise TypeError, "coerce must return [x, y]" unless Array === ary && ary.size == 2
    r = ary[0].__send__(op, ary[1])
    raise ArgumentError, "comparison of #{x.class} with #{y.class} failed" if r.nil?
    r
  end
  private def __u_idiv(a, b)
    q = (Float === a || Rational === a) ? a / b : a.div(b)
    Integer === q ? q : q.floor
  end
  # rb_int_plus: a non-Integer left side goes through s.coerce(c)
  private def __u_int_plus(c, s)
    return c + s if Integer === c
    ary = s.coerce(c)
    raise TypeError, "coerce must return [x, y]" unless Array === ary && ary.size == 2
    ary[0] + ary[1]
  end
  def __u_each
    c, e, s = self.begin, self.end, step
    x = exclude_end?
    if e.nil?
      loop { yield c; c = __u_int_plus(c, s) }
    end
    if s.equal?(0) || s == 0
      loop { yield c }
    end
    len_1 = __u_idiv(e - c, s)
    last = c + s * len_1
    last -= s if x && (last.equal?(e) || last == e)
    if s < 0
      while __u_relop(c, last, :>=)
        yield c
        c += s
      end
    else
      while __u_relop(last, c, :>=)
        yield c
        c += s
      end
    end
    self
  end
  def __u_first(n = nil)
    b, e, s = self.begin, self.end, step
    if n.nil?
      unless e.nil?
        a0, a1 = 0.coerce(s)
        r = a0 <=> a1
        raise ArgumentError, "comparison of #{s.class} with 0 failed" if r.nil?
        return nil if r > 0 && b > e
        return nil if r < 0 && b < e
      end
      return b
    end
    out = []
    return out if n == 0
    __u_each { |v| out << v; break if out.size >= n }
    out
  end
  def __u_to_a
    out = []
    __u_each { |v| out << v }
    out
  end
  # rb_int_plus / rb_int_minus / rb_int_mul: an Integer left side computes, any other goes through y.coerce(x); rb_int_idiv's other side is num_div
  private def __u_int_op(x, y, op)
    return x.__send__(op, y) if Integer === x
    if op == :div
      raise ZeroDivisionError, "divided by 0" if 0 == y
      return (x / y).floor
    end
    ary = y.coerce(x)
    raise TypeError, "coerce must return [x, y]" unless Array === ary && ary.size == 2
    ary[0].__send__(op, ary[1])
  end
  # arith_seq_size for a user-defined Numeric operand (no Float)
  def __u_size
    b, e, s = self.begin, self.end, step
    return Float::INFINITY if e.nil?
    s = Kernel.__to_int(s) unless Numeric === s
    return Float::INFINITY if s == 0
    len_1 = __u_int_op(__u_int_op(e, b, :-), s, :div)
    return 0 if len_1 < 0
    last = __u_int_op(b, __u_int_op(s, len_1, :*), :+)
    (exclude_end? && last == e) ? len_1 : __u_int_op(len_1, 1, :+)
  end
  # Float with a Complex operand: CRuby's ruby_float_step takes NUM2DBL of each (Complex#to_f: RangeError unless the imaginary part is exact 0)
  private def __cplx_float? = Complex === self.end && (Float === self.begin || Float === step)
  private def __cplx_float_seq
    b, e, s = [self.begin, self.end, step].map { |v| Complex === v ? v.to_f : v }
    exclude_end? ? (b...e).step(s) : (b..e).step(s)
  end
  def __generic_first(n = nil)
    if __cplx_float?
      return __cplx_float_seq.first(n) unless n.nil?
      (step > 0 ? self.begin > self.end : self.begin < self.end)   # arith_seq_first: NoMethodError from the Complex's > / <
      return self.begin
    end
    b, e, s = __generic_parts
    out = []
    k = 0
    while n.nil? ? k < 1 : out.size < n
      v = k == 0 ? b : b + k * s
      break unless __generic_in?(v, e, s)
      out << v
      k += 1
    end
    n.nil? ? out[0] : out
  end
  def __generic_to_a
    raise RangeError, "cannot convert endless arithmetic sequence to an array" if self.end.nil?
    return __cplx_float_seq.to_a if __cplx_float?
    b, e, s = __generic_parts
    out = []
    k = 0
    loop do
      v = k == 0 ? b : b + k * s
      break unless __generic_in?(v, e, s)
      out << v
      k += 1
    end
    out
  end
  # last / last(n) of an all-Integer sequence, as CRuby's arith_seq_last (no walk; Bignum begin / end / step ok)
  private def __int_last(*args)
    b = self.begin; e = self.end; s = self.step
    len_1 = (e - b).div(s)
    return(args.empty? ? nil : []) if len_1 < 0
    last = b + s * len_1
    adjusted = exclude_end? && last == e
    last -= s if adjusted
    return last if args.empty?
    len = adjusted ? len_1 : len_1 + 1
    nv = args[0]
    nv = Kernel.__to_int(nv)
    nv = len if nv > len
    raise ArgumentError, "negative array size" if nv < 0
    raise ArgumentError, "array size too big" if nv > (1 << 60) - 1
    raise NoMemoryError, "failed to allocate memory" if nv > 0x7fffffff
    ary = []
    b = last - s * nv
    nv.times { b += s; ary << b }
    ary
  end
  private def __u_last(*args)
    b, e, s = self.begin, self.end, step
    len_1 = __u_idiv(e - b, s)
    return(args.empty? ? nil : []) if len_1 < 0
    last = b + s * len_1
    adjusted = exclude_end? && last == e
    last -= s if adjusted
    return last if args.empty?

    len = adjusted ? len_1 : len_1 + 1
    count = Kernel.__to_int(args[0])
    count = len if count > len
    raise ArgumentError, "negative array size" if count < 0
    raise ArgumentError, "array size too big" if count > (1 << 60) - 1
    raise NoMemoryError, "failed to allocate memory" if count > 0x7fffffff
    b = __u_int_op(last, __u_int_op(s, count, :*), :-)
    Array.new(count) { b = __u_int_op(b, s, :+) }
  end
  def __generic_size
    return __cplx_float_seq.size if __cplx_float?
    b, e, s = __generic_parts
    return Float::INFINITY if e.nil?
    n = ((e - b) / s).floor
    return 0 if n < 0
    n -= 1 if exclude_end? && b + n * s == e
    n + 1
  end
end

class Enumerator
  # `for x in obj` with one target: x is the FIRST value of each yield (CRuby)
  def __for_firsts = map { |*a| a[0] }
end

class Array
  # a blockless permutation / combination / repeated_*: #size counts the array as it is when asked (CRuby)
  private def __comb_enum(meth, *args) = to_enum(meth, *args) { __comb_size(meth, *args) }
  private :__comb_size
  # a blockless cycle(n): cycles when run, sized as the array times n (rb_ary_cycle_size)
  private def __cycle_nb(n) = to_enum(:cycle, n) { next 0 if size == 0; m = __korb_cycle_count(n); m <= 0 ? 0 : size * m }   # rb_ary_cycle_size: empty first
end

class Enumerator::Chain
  undef_method :feed, :next, :next_values, :peek, :peek_values   # no external iteration (CRuby)
end

class Enumerator::Product
  undef_method :feed, :next, :next_values, :peek, :peek_values   # no external iteration (CRuby)
  # Enumerator's own methods read the enumerator struct this class does not have: a block form raises, the blockless one iterates later (CRuby)
  %i[with_index each_with_index with_object each_with_object].each do |m|
    define_method(m) { |*args, &b| b ? raise(TypeError, "wrong argument type product (expected enumerator)") : to_enum(m, *args) }
  end
end

class Enumerator::ArithmeticSequence; class << self; undef_method :new; end; end   # CRuby: no constructor

# ArithmeticSequence < Enumerator (CRuby), but its object is not a KorbEnumerator: Enumerator's own
# C / prelude iterators (map, select, each_slice, zip, ...) read the Enumerator layout, so take
# Enumerable's generic ones (over #each) instead.  next / peek / size / first / with_index etc. are defined above.
class Enumerator::ArithmeticSequence
  %i[collect collect_concat compact drop drop_while each_cons each_slice each_with_index each_with_object
     filter filter_map find_all find_index flat_map grep grep_v group_by lazy map minmax partition reject
     select take_while tally uniq zip].each do |m|
    define_method(m, Enumerable.instance_method(m))
  end
end

# Array / Hash#lazy are C (Range#lazy re-enters through Enumerator#lazy: not covered): mark the base lazy so Lazy#force(*args) / #each(*args) reject
# arguments like the source's #each (CRuby), and a Hash's lazy.each { } answers the Hash.
[Array, Hash].each do |k|
  k.class_eval do
    alias_method :__lazy_c, :lazy
    private :__lazy_c
    def lazy
      l = __lazy_c
      l.instance_variable_set(:@__lazy_src, self)
      l.instance_variable_set(:@__lazy_builtin, true)
      l.instance_variable_set(:@__lazy_src_enum, self) if is_a?(Hash)
      l
    end
  end
end
