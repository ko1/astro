# Marshal — CRuby-compatible (format 4.8) dump/load.
# Pure Ruby.  Byte-compatible with CRuby for the mainstream object graph:
# nil/true/false, Integer (Fixnum + Bignum), Float, String (with encoding),
# Symbol (with symbol links), Array, Hash, Range, Struct, Rational, Complex,
# Class ('c'), Module ('m'), user objects via #_dump ('u') / #marshal_dump ('U')
# and generic instance-variable objects ('o').  Object links ('@') and symbol
# links (';') are emitted for repeated objects, matching CRuby's tables.
module Marshal
  MAJOR_VERSION = 4
  MINOR_VERSION = 8

  def self.dump(*args)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..3)" unless (1..3).cover?(args.size)
    obj, *rest = args
    an_io = limit = nil
    if rest.size == 2                                   # dump(obj, io, limit): an explicit nil io is refused (CRuby)
      limit = rest[1]
      raise TypeError, "instance of IO needed" if rest[0].nil?
      an_io = rest[0]
    elsif rest.size == 1
      if rest[0].is_a?(Integer) && rest[0].bit_length < 63 then limit = rest[0]   # a Bignum is taken for the io
      elsif rest[0].nil? then raise TypeError, "instance of IO needed"
      else an_io = rest[0]
      end
    end
    raise TypeError, "instance of IO needed" if an_io && !an_io.respond_to?(:write)
    if limit
      raise RangeError, "integer #{limit} too big to convert to 'int'" if limit >= 2**31
      raise RangeError, "integer #{limit} too small to convert to 'int'" if limit < -2**31
    end
    # plain data (nil/true/false/Integer/Float/String/Symbol/Array/Hash) is
    # encoded in C; anything else comes back nil and is written below from scratch
    if an_io.nil? && (limit.nil? || limit < 0) && (fast = __marshal_fast_dump(obj))
      return fast
    end
    # An IO/StringIO is not dumpable: CRuby refuses before it starts writing.
    _raise_if_undumpable(obj)
    an_io.binmode if an_io.respond_to?(:binmode)
    st = { syms: {}, objs: {}.compare_by_identity, limit: limit, depth: 0, dest: an_io }
    out = (+"\x04\x08").force_encoding("ASCII-8BIT")   # a byte stream, not text
    _dump(obj, out, st)
    # an append of non-ASCII text may have retagged the buffer; it is bytes
    out.force_encoding("ASCII-8BIT") if out.respond_to?(:force_encoding)
    if an_io
      an_io.write(out) unless out.empty?
      an_io
    else
      out
    end
  end

  # --- dump ------------------------------------------------------------------

  # CRuby marshals the real class name; a user-defined `self.name` override is
  # ignored, so go through Module#name directly.
  MODULE_NAME = Module.instance_method(:name)
  # class2path: a name that is not a constant path (nil, or "#<Module:0x…>::N" under an anonymous module) is anonymous
  def self._class_name(k)
    n = MODULE_NAME.bind_call(k)
    return nil if (n.nil? || n.start_with?("#"))
    # CRuby's class2path: the path must lead back to this very class (a constant re-bound to another class: "X can't be referred to")
    r = nil
    begin
      r = Object.const_get(n)
    rescue NameError
      return n if k.equal?(ARGF.class)   # named by no constant (CRuby: "ARGF.class"); its "no _dump_data" error speaks
      raise ArgumentError, "undefined class/module #{n}"
    end
    raise TypeError, "#{n} can't be referred to" unless r.equal?(k)
    n
  end
  def self._anon_label(k) = MODULE_NAME.bind_call(k) || k.inspect   # the message names the temporary path (#<Module:0x…>::N)

  # A BasicObject subclass has neither #class nor #instance_variables; CRuby
  # reads both from the object header, so go through the unbound methods.
  KLASS_OF = Object.instance_method(:class)
  IVARS_OF = Object.instance_method(:instance_variables)
  IVAR_GET = Object.instance_method(:instance_variable_get)
  def self._klass(o) = KLASS_OF.bind_call(o)
  RESPONDS = Kernel.instance_method(:respond_to?)
  def self._responds?(o, m, priv = false) = RESPONDS.bind_call(o, m, priv)
  IVAR_SET = Kernel.instance_method(:instance_variable_set)
  # CRuby's loader allocates with the class's allocator: a user `def self.allocate` is not called
  ALLOC = Class.instance_method(:allocate)

  # Marshal.dump(obj, limit): each nested value costs one level; a negative
  # limit means unlimited (CRuby).
  def self._dump(o, out, st)
    lim = st[:limit]
    return _dump0(o, out, st) if lim.nil? || lim < 0
    st[:depth] += 1
    raise ArgumentError, "exceed depth limit" if st[:depth] > lim
    begin
      _dump0(o, out, st)
    ensure
      st[:depth] -= 1
    end
  end

  def self._dump0(o, out, st)
    case o
    when nil   then out << "0"; return
    when true  then out << "T"; return
    when false then out << "F"; return
    when Symbol then _symdump(o, out, st); return
    when Integer
      if o >= -0x40000000 && o < 0x40000000
        out << "i"; _long(o, out); return             # compact Fixnum
      end
      # Bignum is a linkable object — fall through
    end
    if ENV.equal?(o) || ARGF.equal?(o)                 # C-backed objects with no _dump_data (CRuby)
      raise TypeError, "no _dump_data is defined for class #{ENV.equal?(o) ? "Object" : "ARGF.class"}"
    end
    id = st[:objs][o]                                  # object link
    if id
      out << "@"; _long(id, out); return
    end
    # Pre-order link id — EXCEPT for #_dump ('u') objects: CRuby indexes the
    # payload's ivar values first and the object itself last, so those
    # register at the end of _dump_udump instead.
    st[:objs][o] = st[:objs].size unless _udump_route?(o)
    _dump_val(o, out, st)                              # depth is counted in _dump
  end

  # Will `o` take the _dump_udump route in _dump_val?  Mirrors its dispatch.
  def self._udump_route?(o)
    case o
    when Class, Module, Integer, Float, Rational, Complex
      false
    when String, Regexp, Array, Hash, Range, Struct
      _user_marshal?(o) && !_responds?(o, :marshal_dump, true)
    else
      return false if defined?(Data) && Data === o
      return false if _responds?(o, :marshal_dump, true)
      _responds?(o, :_dump, true)   # CRuby asks with include_private (Time#_dump is private)
    end
  end

  # A String / Array / Hash / Regexp / Range subclass or a Struct with its own #marshal_dump or #_dump: dumped by
  # that, as CRuby does, not by the builtin layout.  The builtin classes themselves are never asked (the common case).
  PLAIN_LAYOUT__ = { String => true, Array => true, Hash => true, Regexp => true, Range => true }.compare_by_identity.freeze
  def self._user_marshal?(o)
    return false unless String === o || Array === o || Hash === o || Regexp === o || Range === o || Struct === o
    return false if PLAIN_LAYOUT__[_klass(o)]
    _responds?(o, :marshal_dump, true) || _responds?(o, :_dump, true)
  end

  def self._dump_val(o, out, st)
    case o
    when Class  then return _dump_class(o, out, st)    # (before String: Class subjects mis-match `when String`)
    when Module
      n = _class_name(o)
      raise TypeError, "can't dump anonymous module #{_anon_label(o)}" if n.nil?
      _dump_named(o, "m", n, out, st)
      return
    end
    if _user_marshal?(o)                               # CRuby's w_object asks these before the builtin layout
      return _dump_umarshal(o, out, st) if _responds?(o, :marshal_dump, true)
      return _dump_udump(o, out, st)
    end
    case o
    when Integer then _bignum(o, out)                  # Bignum only reaches here
    when String  then _dump_string(o, out, st)
    when Float
      s = _float_str(o)
      out << "f"; _long(s.bytesize, out); out << s.b
    when Regexp  then _dump_regexp(o, out, st)
    when Array   then _dump_array(o, out, st)
    when Hash    then _dump_hash(o, out, st)
    when Range                                         # generic object: class name + 3 ivars
      rnm = _class_name(o.class)
      raise TypeError, "can't dump anonymous class #{o.class}" if rnm.nil?
      out << "o"
      uiv = o.instance_variables                     # a subclass's own (MyRange's @v) follow the three
      _symdump(rnm.to_sym, out, st); _long(3 + uiv.length, out)
      _symdump(:excl, out, st);  _dump(o.__send__(:__uninitialized__) ? nil : o.exclude_end?, out, st)   # an uninitialized Range (allocate) dumps excl nil (CRuby)
      _symdump(:begin, out, st); _dump(o.begin, out, st)
      _symdump(:end, out, st);   _dump(o.end, out, st)
      uiv.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
    when Struct then _dump_struct(o, out, st)
    when Set                                           # CRuby: a plain object carrying @hash
      snm = _class_name(o.class)
      uiv = o.instance_variables
      out << "I" unless uiv.empty?                     # user ivars ride outside the 'o' record
      _wrap_prefix(o, o.class, out, st)                # 'e' extends; a singleton with methods raises here, ahead of the anonymous-class check
      raise TypeError, "can't dump anonymous class #{o.class}" if snm.nil?
      h = Hash.new(false)                              # CRuby's compat hash: default false, 'C:Hash' if by identity
      h.compare_by_identity if o.compare_by_identity?
      o.each { |e| h[e] = true }
      out << "o"
      _symdump(snm.to_sym, out, st); _long(1, out)
      _symdump(:@hash, out, st); _dump(h, out, st)
      _dump_ivars(o, uiv, out, st) unless uiv.empty?
    when Rational                                      # 'U' user-marshal
      out << "U"; _symdump(o.class.equal?(Rational) ? :Rational : o.class.name.to_sym, out, st); _dump([o.numerator, o.denominator], out, st)
    when Complex
      out << "U"; _symdump(o.class.equal?(Complex) ? :Complex : o.class.name.to_sym, out, st); _dump([o.real, o.imaginary], out, st)
    else
      _raise_if_undumpable(o)
      if defined?(Data) && Data === o
        _dump_data(o, out, st)
      elsif _responds?(o, :marshal_dump, true)
        _dump_umarshal(o, out, st)
      elsif _responds?(o, :_dump, true)
        _dump_udump(o, out, st)
      elsif Time === o                                 # a T_DATA in CRuby: only _dump_data can dump it ('d')
        raise TypeError, "no _dump_data is defined for class #{o.class}" unless _responds?(o, :_dump_data, true)
        name = _class_name(o.class)
        raise TypeError, "can't dump anonymous class #{o.class}" if name.nil?
        v = o.__send__(:_dump_data)
        out << "d"; _symdump(name.to_sym, out, st)
        _dump(v, out, st)
      elsif Exception === o
        _dump_exception(o, out, st)
      elsif (b = __builtin_base(_klass(o)))            # String.clone's instances: CRuby goes by the T_STRING layout
        if b == String then _dump_string(o, out, st)
        elsif b == Array then _dump_array(o, out, st)
        elsif b == Hash then _dump_hash(o, out, st)
        elsif b == Regexp then _dump_regexp(o, out, st)
        else _dump_generic(o, out, st)
        end
      else
        _dump_generic(o, out, st)
      end
    end
  end

  # 'e' (extend module) and 'C' (subclass) prefixes, outermost after any 'I'.
  # Also enforces the TypeErrors CRuby raises for un-dumpable singletons.
  def self._wrap_prefix(o, base, out, st)
    # __own_singleton__, not #singleton_class: materializing one would unchill a
    # chilled String literal (and warn under -w) just for being dumped.
    sing = (o.send(:__own_singleton__) rescue nil)
    unless (o.singleton_methods(false) rescue []).empty? &&
           (sing.nil? || (sing.instance_variables rescue []).empty?)
      raise TypeError, "singleton can't be dumped"
    end
    exts = (sing ? (sing.included_modules - o.class.included_modules rescue []) : [])
    unless exts.empty?
      anc = sing.ancestors                             # [prepended…, sing, extended…, class…]
      si = anc.index(sing) || 0
      pre = anc[0...si] & exts
      exts -= pre
      pre.each do |m|
        nm = _class_name(m)
        raise TypeError, "can't dump anonymous class #{_anon_label(m)}" if nm.nil?
        out << "e"; _symdump(nm.to_sym, out, st)
      end
      unless pre.empty?                                # the marker: the object's own class
        out << "e"; _symdump(_class_name(_klass(o)).to_sym, out, st)
      end
    end
    exts.each do |m|
      nm = _class_name(m)
      raise TypeError, "can't dump anonymous class #{_anon_label(m)}" if nm.nil?
      out << "e"; _symdump(nm.to_sym, out, st)
    end
    k = _klass(o)
    if k != base
      nm = _class_name(k)
      raise TypeError, "can't dump anonymous class #{k}" if nm.nil?
      out << "C"; _symdump(nm.to_sym, out, st)
    end
  end

  def self._dump_array(o, out, st)
    uiv = o.instance_variables
    out << "I" unless uiv.empty?
    _wrap_prefix(o, Array, out, st)
    n = o.length
    out << "["; _long(n, out)
    i = 0
    while i < n                                        # an element's _dump may change the array (CRuby checks each step)
      _dump(o[i], out, st)
      raise RuntimeError, "array modified during dump" if o.length != n
      i += 1
    end
    _dump_ivars(o, uiv, out, st) unless uiv.empty?
  end

  def self._dump_hash(o, out, st)
    raise TypeError, "can't dump hash with default proc" if o.default_proc
    uiv = o.instance_variables
    r2k = Hash.ruby2_keywords_hash?(o)                  # the :K pseudo-ivar (DRb passes such args)
    out << "I" unless uiv.empty? && !r2k
    _wrap_prefix(o, Hash, out, st)
    if o.compare_by_identity?                           # CRuby marks this with a 'C:Hash' wrapper
      out << "C"; _symdump(:Hash, out, st)
    end
    if o.default.nil?
      out << "{"; _long(o.size, out)
    else
      out << "}"; _long(o.size, out)
    end
    o.each { |k, v| _dump(k, out, st); _dump(v, out, st) }
    _dump(o.default, out, st) unless o.default.nil?
    if r2k
      _long(uiv.length + 1, out)
      _symdump(:K, out, st); _dump(true, out, st)
      uiv.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
    elsif !uiv.empty?
      _dump_ivars(o, uiv, out, st)
    end
  end

  def self._dump_regexp(o, out, st)
    src = o.source
    # A Regexp's encoding rides in the same :E / :encoding ivar as a String's;
    # an ASCII-8BIT Regexp with no ivars needs no wrapper at all.
    enc = _enc_marker(o.encoding.name)
    uiv = o.instance_variables
    out << "I" if enc || !uiv.empty?
    _wrap_prefix(o, Regexp, out, st)
    out << "/"; _long(src.bytesize, out); out << src.b
    out << (o.options & 0xff).chr
    return if !enc && uiv.empty?
    _long((enc ? 1 : 0) + uiv.length, out)
    _write_enc(enc, out, st) if enc
    uiv.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
  end

  # CRuby raises TypeError for objects with no _dump_data (unmarshalable core types).
  # (StringIO, StringScanner, Monitor ... are Ruby here but C data objects there.)
  # T_DATA in CRuby; ArithmeticSequence is an Enumerator there but not a subclass here
  UNDUMPABLE = %w[Thread Mutex Thread::Mutex Binding Method UnboundMethod
                  StringIO StringScanner File::Stat Enumerator Dir Fiber Ractor::Port Monitor
                  Enumerator::ArithmeticSequence Thread::Backtrace::Location
                  ObjectSpace::WeakMap ObjectSpace::WeakKeyMap].freeze
  # these say "can't dump X" instead
  CANT_DUMP = %w[IO MatchData Thread::Queue Thread::ConditionVariable].freeze
  # the verdict per class (keyed by object_id: stable under a moving GC); a class
  # created later cannot be a subclass of one loaded later, so entries never go stale
  @__undump_verdict = {}
  def self._raise_if_undumpable(o)
    k = Kernel.instance_method(:class).bind_call(o)       # o may be a BasicObject
    v = @__undump_verdict.fetch(k.__id__) { @__undump_verdict[k.__id__] = _undump_verdict(o) }
    raise TypeError, v if v
  end
  def self._undump_verdict(o)
    return "no _dump_data is defined for class #{o.class}" if Proc === o || Method === o
    CANT_DUMP.each do |n|
      k = (Object.const_get(n) rescue nil)
      return "can't dump #{o.class}" if k && k === o
    end
    UNDUMPABLE.each do |n|
      k = (Object.const_get(n) rescue nil)
      # Module#=== , not #is_a? — a BasicObject subclass has no #is_a?.
      return "no _dump_data is defined for class #{o.class}" if k && k === o
    end
    # an instance of a cloned core class (ConditionVariable.dup): the T_DATA of the original, its #marshal_dump if kept
    b = __builtin_base(Kernel.instance_method(:class).bind_call(o))
    if b && (bn = b.name)
      return (_responds?(o, :marshal_dump, true) ? "can't dump #{o.class}" : "no _dump_data is defined for class #{o.class}") if CANT_DUMP.include?(bn)
      return "can't dump #{o.class}" if bn == "MatchData"
      return "no _dump_data is defined for class #{o.class}" if UNDUMPABLE.include?(bn)
    end
    nil
  end

  def self._dump_struct(o, out, st)
    name = _class_name(o.class)
    uiv = o.instance_variables
    out << "I" unless uiv.empty?
    _wrap_prefix(o, o.class, out, st)                  # 'e' extends only; a singleton with methods is refused before the class name is looked at (w_extended)
    raise TypeError, "can't dump anonymous class #{o.class}" if name.nil?
    out << "S"; _symdump(name.to_sym, out, st)
    mem = o.members; vals = o.to_a
    _long(mem.length, out)
    mem.each_with_index { |m, i| _symdump(m, out, st); _dump(vals[i], out, st) }
    _dump_ivars(o, uiv, out, st) unless uiv.empty?
  end

  def self._dump_data(o, out, st)
    name = _class_name(o.class)
    _wrap_prefix(o, o.class, out, st)                  # 'e' extends only ('S' carries the name)
    raise TypeError, "can't dump anonymous class #{o.class}" if name.nil?
    out << "S"; _symdump(name.to_sym, out, st)
    mem = o.class.members
    _long(mem.length, out)
    mem.each { |m| _symdump(m, out, st); _dump(o.__send__(m), out, st) }
  end

  def self._dump_ivars(o, ivars, out, st)
    _long(ivars.length, out)
    ivars.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
  end

  def self._dump_class(o, out, st)
    raise TypeError, "singleton class can't be dumped" if o.singleton_class?   # w_object: the class itself (an object with singleton methods is "singleton can't be dumped")
    n = _class_name(o)
    raise TypeError, "can't dump anonymous class #{_anon_label(o)}" if n.nil?
    _dump_named(o, "c", n, out, st)
  end

  # 'c'/'m' record whose payload is the class/module NAME.  A non-ASCII name
  # carries the name's encoding, like any other String (CRuby wraps it in 'I').
  def self._dump_named(o, tag, n, out, st)
    if n.ascii_only?
      out << tag; _long(n.bytesize, out); out << n
    else
      out << "I" << tag; _long(n.bytesize, out); out << n
      _long(1, out); _write_enc(_str_enc_marker(n), out, st)
    end
  end

  def self._dump_umarshal(o, out, st)
    name = _class_name(_klass(o))
    raise TypeError, "can't dump anonymous class #{_klass(o)}" if name.nil?
    d = o.__send__(:marshal_dump)                      # any visibility (ai4r's is protected)
    raise RuntimeError, "#{_klass(o)}#marshal_dump returned same class instance" if _klass(d).equal?(_klass(o))
    out << "U"; _symdump(name.to_sym, out, st); _dump(d, out, st)
  end

  # A Time built with a timezone OBJECT carries that object as #zone; CRuby
  # marshals its #name (and lets the NoMethodError through when it has none).
  def self._time_zone_name(z)
    return z.dup.force_encoding("US-ASCII") if z.is_a?(String)
    return nil if z.nil?
    z.name.to_s.dup.force_encoding("US-ASCII")
  end

  def self._dump_udump(o, out, st)
    name = _class_name(_klass(o))
    raise TypeError, "can't dump anonymous class #{_klass(o)}" if name.nil?
    busy = (st[:udump] ||= {}.compare_by_identity)
    raise RuntimeError, "can't dump recursive object using _dump()" if busy.key?(o)
    busy[o] = true
    begin
      _dump_udump0(o, name, out, st)
    ensure
      busy.delete(o)
    end
  end
  def self._dump_udump0(o, name, out, st)
    lim = st[:limit]
    d = o.__send__(:_dump, lim.nil? || lim < 0 ? -1 : lim - st[:depth])   # the depth left (CRuby)
    unless String === d
      raise TypeError, "_dump() must return string"
    end
    enc = _str_enc_marker(d)
    ivars = d.instance_variables
    # Time copies its own ivars onto the payload String before adding the zone
    # pseudo-ivars, so they come out first and take the earlier link ids.
    own = Time === o ? o.instance_variables : []
    # Time's zone rides along as the pseudo-ivars :offset / :zone (no '@' — CRuby
    # writes them straight into the payload's ivar table, so they are invisible
    # to #instance_variables).
    extra = if Time === o
              o.utc? ? [[:zone, "UTC".dup.force_encoding("US-ASCII")]]   # UTC: the zone alone, no offset
                     : [[:offset, o.utc_offset], [:zone, _time_zone_name(o.zone)]]
            else []
            end
    if Time === o && (sub = o.nsec % 1000) != 0
      # digits below the microsecond, packed BCD without sign (CRuby's :submicro):
      # 789ns → "\x78\x90", 700ns → "\x70"
      b0 = ((sub / 100) << 4) | ((sub / 10) % 10)
      b1 = (sub % 10) << 4
      extra.unshift([:submicro, (b1 == 0 ? [b0] : [b0, b1]).pack("C*")])
    end
    if Time === o && (nano = o.nsec % 1000 + (o.instance_variable_get(:@__subns) || 0)) != 0
      # below the microsecond, exactly (CRuby's nano_num / nano_den, written whenever it is not zero)
      extra.unshift([:nano_num, nano.numerator], [:nano_den, nano.denominator])
    end
    if enc || !ivars.empty? || !extra.empty? || !own.empty?
      out << "I"
      out << "u"; _symdump(name.to_sym, out, st); _long(d.bytesize, out); out << d.b
      _long((enc ? 1 : 0) + ivars.length + extra.length + own.length, out)
      _write_enc(enc, out, st) if enc
      own.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
      extra.each { |nm, v| _symdump(nm, out, st); _dump(v, out, st) }
      ivars.each { |iv| _symdump(iv, out, st); _dump(d.instance_variable_get(iv), out, st) }
    else
      out << "u"; _symdump(name.to_sym, out, st); _long(d.bytesize, out); out << d.b
    end
    # CRuby indexes the payload's ivar values BEFORE the object itself, so the
    # object gets its link id only now (see _dump0's deferred registration).
    st[:objs][o] = st[:objs].size unless st[:objs].key?(o)
  end

  # NameError's receiver is NOT dumped (CRuby keeps it in a hidden ivar that
  # Marshal skips, so `receiver` raises "no receiver is available" after a
  # round trip).  Dumping it would also make an ordinary NoMethodError
  # undumpable whenever the receiver is, say, a File -- rspec-support's
  # `in_sub_process` marshals exceptions back over a pipe.
  EXC_SKIP_IVARS__ = [:@__receiver, :@__has_recv, :@__priv_call, :@__lvars].freeze   # @__lvars: CRuby keeps local_variables in a hidden ivar too

  # Exception: CRuby stores the message and backtrace as the pseudo-ivars
  # :mesg and :bt (no '@'), ahead of any real instance variables.
  # The pseudo-ivar names CRuby writes (no '@') for the state koruby keeps in @__ ivars.
  EXC_PSEUDO__ = { :@__name => :name, :@__args => :args, :@__key => :key, :@__receiver => :receiver,
                   :@__status => :status, :@__errno => :errno, :@__matchee => :matchee }.freeze
  def self._dump_exception(o, out, st)
    name = _class_name(o.class)
    raise TypeError, "can't dump anonymous class #{o.class}" if name.nil?
    _wrap_prefix(o, o.class, out, st)
    out << "o"; _symdump(name.to_sym, out, st)
    uiv = IVARS_OF.bind_call(o)                          # the internal ones too (Exception#instance_variables hides them)
    uiv -= EXC_SKIP_IVARS__ if NameError === o || FrozenError === o   # a KeyError keeps its receiver (CRuby)
    uiv -= [:@__priv_call, :@__bt_locs, :@__bt_orig]   # backtrace_locations memo / the positions kept by set_backtrace: CRuby does not dump them
    has_priv = NoMethodError === o                     # CRuby writes private_call? (false when unset)
    priv = has_priv && IVARS_OF.bind_call(o).include?(:@__priv_call) && IVAR_GET.bind_call(o, :@__priv_call) ? true : false
    pseudo = uiv.select { EXC_PSEUDO__.key?(_1) }
    pseudo -= [:@__args] unless has_priv                # only NoMethodError has args
    pseudo |= [:@__errno] if SystemCallError === o && !pseudo.include?(:@__errno)   # raised from C: the class's errno
    uiv = uiv - pseudo - [:@__has_recv]
    cause = (o.cause rescue nil)                       # only set on a raised exception
    _long(2 + (cause ? 1 : 0) + pseudo.length + (has_priv ? 1 : 0) + uiv.length, out)
    _symdump(:mesg, out, st); _dump(o.respond_to?(:__raw_mesg, true) ? o.send(:__raw_mesg) : o.message, out, st)
    _symdump(:bt, out, st);   _dump(o.backtrace, out, st)
    if cause
      _symdump(:cause, out, st); _dump(cause, out, st)
    end
    pseudo.each { |iv| _symdump(EXC_PSEUDO__[iv], out, st); _dump(iv == :@__errno && !IVARS_OF.bind_call(o).include?(iv) ? o.errno : IVAR_GET.bind_call(o, iv), out, st) }
    if has_priv
      _symdump(:private_call?, out, st); _dump(priv, out, st)
    end
    uiv.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
  end

  def self._dump_generic(o, out, st)
    raise TypeError, "no _dump_data is defined for class #{o.class}" if _responds?(o, :__q_ready, true)   # a Queue (or a dup of the class): C data in CRuby
    k = _klass(o)
    name = _class_name(k)
    raise TypeError, "can't dump anonymous class #{k}" if name.nil?
    _wrap_prefix(o, k, out, st)                        # 'e' extends only ('o' carries the name)
    ivars = IVARS_OF.bind_call(o)
    vals = ivars.map { |iv| IVAR_GET.bind_call(o, iv) }   # read first: a child's marshal_dump may change them (Bug #15968)
    __marshal_mark_plain(o)                            # its next instances can take the C dumper
    out << "o"
    _symdump(name.to_sym, out, st); _long(ivars.length, out)
    ivars.each_with_index { |iv, i| _symdump(iv, out, st); _dump(vals[i], out, st) }
  end

  def self._dump_string(o, out, st)
    enc = _str_enc_marker(o)
    uiv = o.instance_variables
    # no fast path that skips _wrap_prefix: a String extended with a module still
    # has o.class == String but needs the 'e' marker.
    out << "I" if enc || !uiv.empty?
    _wrap_prefix(o, String, out, st)
    len = o.bytesize
    out << "\""; _long(len, out)
    if (dest = st[:dest]) && out.bytesize >= 8192          # w_nbyte: a full buffer goes to the io as the dump goes
      out.force_encoding("ASCII-8BIT")
      dest.write(out.dup)
      out.clear
      raise RuntimeError, "string modified during dump" if o.bytesize != len   # the write ran user code (w_bytes checks the length)
    end
    out << o.b
    if enc || !uiv.empty?
      _long((enc ? 1 : 0) + uiv.length, out)
      _write_enc(enc, out, st) if enc
      uiv.each { |iv| _symdump(iv, out, st); _dump(o.instance_variable_get(iv), out, st) }
    end
  end

  # Encoding marker for a String, or nil for ASCII-8BIT (dumped bare).
  #   [:E, true]  → UTF-8      [:E, false] → US-ASCII
  #   [:encoding, name] → any other (transcoding domain)
  def self._enc_marker(name)
    case name
    when "UTF-8"      then [:E, true]
    when "US-ASCII"   then [:E, false]
    when "ASCII-8BIT" then nil
    else [:encoding, name]
    end
  end

  def self._str_enc_marker(s)
    _enc_marker(s.encoding.name)
  end

  def self._write_enc(enc, out, st)
    if enc[0] == :E
      _symdump(:E, out, st); _dump0(enc[1], out, st)   # the encoding marker costs no depth (CRuby's w_encoding)
    else
      _symdump(:encoding, out, st)
      # the name is an object of the stream: one per encoding, a repeat links (CRuby)
      nm = ((st[:encnames] ||= {})[enc[1]] ||= enc[1].b)
      if (id = st[:objs][nm])
        out << "@"; _long(id, out)
      else
        st[:objs][nm] = st[:objs].size
        out << "\""; _long(nm.bytesize, out); out << nm
      end
    end
  end

  # Symbol: bare for ASCII, I-wrapped with encoding for non-ASCII; links on repeat.
  def self._symdump(sym, out, st)
    id = st[:syms][sym]
    if id
      out << ";"; _long(id, out); return
    end
    st[:syms][sym] = st[:syms].size
    s = SYM_NAME.bind_call(sym)                       # not #to_s: a program may have redefined it
    if s.ascii_only? || _str_enc_marker(s).nil?
      # ASCII symbol → bare; likewise a binary (ASCII-8BIT) symbol — no
      # encoding annotation exists for it (CRuby dumps just `:` + bytes).
      out << ":"; _long(s.bytesize, out); out << s.b
    else
      out << "I"; out << ":"; _long(s.bytesize, out); out << s.b
      _long(1, out); _write_enc(_str_enc_marker(s), out, st)
    end
  end

  # CRuby's compact "long" (Fixnum) encoding.
  def self._long(n, out)
    if n == 0
      out << 0.chr
    elsif n > 0 && n < 123
      out << (n + 5).chr
    elsif n < 0 && n > -124
      out << ((n - 5) & 0xff).chr
    else
      bytes = []
      v = n
      if n > 0
        while v > 0
          bytes << (v & 0xff); v >>= 8
        end
        out << bytes.length.chr
      else
        while v < -1
          bytes << (v & 0xff); v >>= 8
        end
        out << ((-bytes.length) & 0xff).chr
      end
      bytes.each { |b| out << b.chr }
    end
  end

  # 'l' Bignum: sign byte, length in 2-byte words (as a long), then LE words.
  def self._bignum(n, out)
    out << "l"
    out << (n < 0 ? "-" : "+")
    hex = n.abs.to_s(16)                                 # one conversion: word-by-word shifting is quadratic
    hex = "0" * (-hex.size % 4) + hex
    _long(hex.size / 4, out)
    out << [hex].pack("H*").reverse
  end

  def self._float_str(f)
    return "inf" if f == Float::INFINITY
    return "-inf" if f == -Float::INFINITY
    return "nan" if f.nan?
    return (1 / f < 0 ? "-0" : "0") if f == 0.0
    # CRuby's w_float formats the shortest round-tripping digit string `digits`
    # with the decimal point at `decpt`: exponential when decpt is far from the
    # digits, otherwise plain.  Float#to_s gives us the same digits.
    s = f.to_s
    sign = s.start_with?("-") ? (s = s[1..]; "-") : ""
    mant, _, exp = s.partition("e")
    exp = exp.empty? ? 0 : exp.to_i
    intpart, _, frac = mant.partition(".")
    decpt = (intpart == "0" ? -(frac.length - frac.sub(/\A0+/, "").length) : intpart.length) + exp
    digits = (intpart + frac).sub(/\A0+/, "").sub(/0+\z/, "")
    digits = "0" if digits.empty?
    if decpt < -3 || decpt > digits.length
      e = digits.length > 1 ? "#{digits[0]}.#{digits[1..]}" : digits
      "#{sign}#{e}e#{decpt - 1}"
    elsif decpt > 0
      rest = digits[decpt..]
      "#{sign}#{digits[0, decpt]}#{rest.empty? ? "" : ".#{rest}"}"
    else
      "#{sign}0.#{"0" * -decpt}#{digits}"
    end
  end

  # --- load ------------------------------------------------------------------

  def self.load(source, proc = nil, freeze: false)
    data = source
    # plain data (nil/true/false/Integer/Float/String/Symbol/Array/Hash) is
    # decoded in C; anything else comes back nil and is read below from scratch
    if proc.nil? && !freeze && String === data && data.instance_of?(String) && (r = __marshal_fast_load(data))
      return r[0]
    end
    from_io = false
    io = nil
    str = String === data ? data : (data.respond_to?(:to_str, true) ? String.try_convert(data) : nil)   # rb_check_string_type (a #to_str answering nil is not a String) comes before the IO test
    unless str || (data.respond_to?(:read) && data.respond_to?(:getbyte))   # CRuby: #getbyte + #read
      raise TypeError, "instance of IO needed"
    end
    data = str if str
    if data.respond_to?(:read) && !(String === data)
      from_io = true
      data.binmode if data.respond_to?(:binmode)   # CRuby switches the stream to bytes first
      # NOT `data.read`: a stream can carry several dumps back to back and stay
      # open (the `parallel` gem feeds forked workers that way), so slurping it
      # waits for an EOF that never comes.  Pull only what each object needs.
      io = data
      data = "".b
    end
    data = data.string if data.respond_to?(:string)
    if io.nil? && (data.nil? || data.bytesize == 0)
      raise from_io ? EOFError.new("end of file reached") : ArgumentError.new("marshal data too short")
    end
    st = { s: data, i: 0, io: io, syms: [], objs: [], readable: 0,
           # objects registered but not yet finished (CRuby's partial_objects):
           # a link to one of these is a back-reference inside a cycle, so it
           # fires neither the caller's proc nor the freeze/dedup step.
           partial: {}.compare_by_identity,
           # _load / marshal_load results never leave that set in CRuby, so a
           # link to them stays silent forever.
           nocb: {}.compare_by_identity,
           fstr: {},                                  # freeze: true string dedup
           proc: proc, freeze: freeze }
    maj = _byte(st); min = _byte(st)
    if maj != MAJOR_VERSION || min > MINOR_VERSION
      raise TypeError,
            "incompatible marshal file format (can't be read)\n" \
            "\tformat version #{MAJOR_VERSION}.#{MINOR_VERSION} required; " \
            "#{maj}.#{min} given"
    end
    if min < MINOR_VERSION && $VERBOSE   # an older minor still loads (r_object's rb_warning)
      warn("incompatible marshal file format (can be read)\n" \
           "\tformat version #{MAJOR_VERSION}.#{MINOR_VERSION} required; #{maj}.#{min} given", uplevel: 1)
    end
    _read(st)
  end
  class << self; alias restore load; end

  # Resolve a possibly '::'-qualified constant name for load; ArgumentError if absent.
  # inherit=false: rb_path_to_class does not fall back to Object, so a name that
  # only resolves through the ancestor chain is "undefined" for Marshal.
  def self._const(name)
    name = name.to_s
    # a class path arrives as raw bytes; constant names are interned with their
    # encoding, so read valid UTF-8 as UTF-8 (a multibyte class name)
    if name.encoding == Encoding::BINARY && !name.ascii_only?
      u = name.dup.force_encoding(Encoding::UTF_8)
      name = u if u.valid_encoding?
    end
    segs = name.split("::")
    segs.each_with_index.reduce(Object) do |m, (n, i)|
      m.const_get(n, false)
    rescue NameError
      # a name interned in another encoding (ISO-8859-1 "R\xE9sum\xE9"): the path carries no tag, match the bytes
      if !n.ascii_only? && (hit = (m.constants(false) rescue []).find { |s| s.to_s.b == n.b })
        next m.const_get(hit, false)
      end
      # CRuby names the path up to the missing segment, "::" included when more follow
      raise ArgumentError, "undefined class/module #{segs[0..i].join("::")}#{i < segs.size - 1 ? "::" : ""}"
    end
  end

  # CRuby's `readable`: a lower bound of the bytes the objects still pending in
  # open containers need (each element takes at least one).  It decides how a
  # stream that runs dry is reported, and never reads past the current dump.
  def self._elems(st, n, per)
    st[:readable] += (n - 1) * per
    n.times { yield; st[:readable] -= per }
    st[:readable] += per
  end
  private_class_method :_elems

  # Top up the buffer from the stream (no-op for a String source), the way
  # CRuby's marshal.c reads an IO: one byte with nothing pending is #getbyte
  # (a dry stream is EOFError); otherwise at least `readable` bytes are read
  # and a short read is "marshal data too short".
  def self._need(st, n, bytes = false)
    io = st[:io]
    return if io.nil?
    have = st[:s].bytesize - st[:i]
    return if have >= n
    rd = st[:readable]
    if !bytes && have == 0 && rd <= 0
      b = io.getbyte                                   # CRuby's r_byte with nothing pending
      raise EOFError, "end of file reached" if b.nil?
      st[:s] << b
      return
    end
    need = n - have
    want = !bytes ? [rd, 8192].min : ((rd > 0 || have > 0) ? [need, [rd + 1, 8192].min].max : need)
    want = need if want < need
    chunk = io.read(want)
    raise ArgumentError, "marshal data too short" if chunk.nil? || chunk.bytesize < (!bytes ? want : need)
    st[:s] << chunk
    while st[:s].bytesize - st[:i] < n
      chunk = io.read(n - (st[:s].bytesize - st[:i]))
      raise ArgumentError, "marshal data too short" if chunk.nil? || chunk.empty?
      st[:s] << chunk
    end
  end

  def self._byte(st)
    _need(st, 1)
    b = st[:s].getbyte(st[:i])
    raise ArgumentError, "marshal data too short" if b.nil?
    st[:i] += 1
    b
  end

  PENDING__ = Object.new.freeze                        # a reserved entry whose object is not built yet (CRuby's Qundef)
  private_constant :PENDING__

  def self._reg(st, obj)                               # register a linkable object
    if (i = st[:reuse])
      st[:reuse] = nil                                 # a 'C'/'e' wrapper reserved this slot
      st[:objs][i] = obj
    else
      st[:objs] << obj
    end
    st[:partial][obj] = true
    obj
  end

  # Rebuild `inner` as an instance of cls.  #allocate (not .new) because the
  # subclass's #initialize may take arguments Marshal knows nothing about.
  def self._reclass(cls, inner)
    case inner
    when String
      s = (cls.allocate rescue cls.new); s.replace(inner); s
    when Array
      a = (cls.allocate rescue cls.new); a.replace(inner); a
    when Hash
      return inner.compare_by_identity if cls == Hash    # 'C:Hash' marks compare_by_identity
      h = (cls.allocate rescue cls.new)
      inner.each { |k, v| h[k] = v }
      h.compare_by_identity if inner.compare_by_identity?   # nested 'C:SubHash' + 'C:Hash'
      h.default = inner.default                          # '}' carries it
      h
    when Regexp                                        # the subclass's own #initialize may take other arguments
      r = ALLOC.bind_call(cls); (cls <= Regexp ? Regexp : cls).instance_method(:initialize).bind_call(r, inner.source, inner.options); r   # Regexp.clone: its own copy   # looked up now: not yet defined when this file loads
    else inner
    end
  rescue StandardError
    inner
  end

  # An 'o' record can only rebuild a plain ivar-carrying object; CRuby checks
  # that the allocated value is a T_OBJECT and calls anything else a format
  # error.  These are the core classes that allocate something else.
  NOT_PLAIN_OBJECT = [String, Array, Hash, Regexp, Float, Integer, Symbol,
                      Struct, Module, IO, Dir, MatchData, Proc, Method].freeze
  def self._check_o_type(klass)
    if NOT_PLAIN_OBJECT.any? { |b| klass <= b }
      raise ArgumentError, "dump format error"
    end
  end

  # A 'C' wrapper must name a subclass of the wrapped value's own core type
  # (CRuby compares the allocated types and calls a mismatch a format error).
  def self._uclass_check(cls, inner)
    base = case inner
           when String then String
           when Array  then Array
           when Hash   then Hash
           when Regexp then Regexp
           end
    # master (20937c9b8e) refuses a Regexp user class that is no Regexp subclass (a Regexp.clone); String / Array / Hash clones still load
    raise ArgumentError, "dump format error (user class)" if base.nil? || !(cls <= base || (base != Regexp && __builtin_base(cls) == base))
  end

  # #cause has no setter — Kernel#raise's cause: keyword is the only builder, so
  # raise the exception here and catch it back.
  EXC_INIT = Exception.instance_method(:initialize)
  RANGE_INIT = Range.instance_method(:initialize)
  SYM_NAME = Symbol.instance_method(:name)
  SET_MERGE = Set.instance_method(:merge)
  def self._exc_with_cause(exc, cause)
    cc = cause
    while cc                                            # raise would silently drop a cycle; Marshal reports it (CRuby)
      raise ArgumentError, "circular causes" if cc.equal?(exc)
      cc = (cc.cause rescue nil)
    end
    raise exc, cause: cause
  rescue ArgumentError => e
    raise if e.message == "circular causes"
    e
  rescue Exception => e
    e
  end

  # 'd' rebuilds an object that wraps native state (CRuby's T_DATA).  koruby has
  # no such type tag, so the classes that qualify are named here.
  DATA_CLASSES = [Dir, Time].freeze

  # Object#freeze itself, so a user-defined #freeze is not called (CRuby freezes
  # internally).
  FREEZE = Kernel.instance_method(:freeze)

  def self._read(st, cb = true)
    st[:link] = false                         # only OUR _read0 may set it (a bare _read0 for a
    v = _read0(st)                            # structural name must not leak its symlink flag here)
    was_link = st[:link]; st[:link] = false
    return v if was_link                      # symlink / in-cycle link: nothing left to do
    st[:partial].delete(v)                    # this object is now fully built
    # `freeze: true` hands out frozen objects — freeze on the way out, once the
    # container has been filled, and before the caller's proc sees it.  Classes
    # and modules are left alone (CRuby does not freeze them), and Strings are
    # deduplicated the way rb_str_to_interned_str does.
    if st[:freeze] && !(Module === v)
      if v.instance_of?(String) && v.instance_variables.empty?   # only a plain String is interned (a subclass keeps its class)
        v = (st[:fstr][v] ||= (FREEZE.bind_call(v); v))
      else
        FREEZE.bind_call(v)
      end
    end
    # The proc sees each object as it is BUILT and its return value replaces it.
    p = cb && st[:proc]
    p ? p.call(v) : v
  end

  # Only a real back-reference may leave st[:link] set.  A record reads names
  # (class, ivar, member) through _read0 too, and those are often symbol links —
  # that must not make the record itself look like a back-reference.
  # A Symbol is interned by (bytes, encoding), so an 'I'-wrapped symbol has to be
  # re-interned once its :E / :encoding marker is seen — force_encoding cannot
  # retag a Symbol.  The symbol table entry it already took is rewritten too, so
  # later ';' links resolve to the same Symbol.
  def self.__resym(st, sym, enc)
    s = sym.to_s.dup.force_encoding(enc)
    raise ArgumentError, "invalid byte sequence in #{s.encoding}: #{s.inspect}" unless s.valid_encoding?   # r_symreal
    re = (s.to_sym rescue sym)
    i = st[:syms].rindex(sym)
    st[:syms][i] = re if i
    re
  end

  HASH_ALLOC_MAX__ = 1 << 27                          # entries; a bigger declared size fails to allocate in CRuby (approximation)
  def self._read0(st)
    _need(st, 1)
    t = st[:s].getbyte(st[:i])
    v = _read_body(st)
    st[:link] = false unless t == 0x40 || t == 0x3b
    v
  end

  # Modules of the 'e' wrappers around this object; a 'U' takes them before
  # its marshal_load, anything else gets them once it is built (CRuby's extmod).
  def self._read_body(st)
    ext = st.delete(:ext)
    v = _read_body1(st, ext)
    _apply_ext(v, ext) if ext
    v
  end

  # 'e' wrappers, outermost first.  An 'e' naming the object's own class marks the
  # ones before it as prepended to its singleton class (CRuby's w_extended).
  def self._apply_ext(v, ext)
    ci = ext.index { |m| m.is_a?(Class) }
    return ext.reverse_each { |m| _extend(v, m) } if ci.nil?
    _extend(v, ext[ci])                                  # checks the class
    ext[(ci + 1)..].reverse_each { |m| _extend(v, m) }
    ext[0...ci].reverse_each { |m| v.singleton_class.prepend(m) }
  end

  def self._extend(obj, m)
    if m.is_a?(Class)
      raise ArgumentError, "prepended class #{m} differs from class #{obj.class}" unless obj.class.equal?(m)
    else
      obj.extend(m)
    end
  end

  def self._read_body1(st, ext)
    t = _byte(st)
    case t
    when 0x30 then nil                                  # '0'
    when 0x54 then true                                 # 'T'
    when 0x46 then false                                # 'F'
    when 0x69 then _rlong(st)                            # 'i' Fixnum
    when 0x40                                            # '@' object link
      li = _rlong(st)
      raise ArgumentError, "dump format error (unlinked)" unless li >= 0 && li < st[:objs].size
      v = st[:objs][li]
      raise ArgumentError, "dump format error (bad link)" if PENDING__.equal?(v)
      # A link to a finished object is a normal value (it freezes and fires the
      # proc again); one to an unfinished object, or to a _load result, is not.
      st[:link] = true if st[:partial].key?(v) || st[:nocb].key?(v)
      v
    when 0x6c                                            # 'l' Bignum
      sign = _byte(st)
      raise ArgumentError, "invalid Bignum sign" unless sign == 0x2b || sign == 0x2d
      nwords = _rlong(st)
      mag = _bytes(st, 2 * nwords).b.reverse.unpack1("H*").to_i(16)
      _reg(st, sign == 0x2d ? -mag : mag)
    when 0x3a                                            # ':' symbol
      n = _rlong(st); sym = _bytes(st, n).b.to_sym     # raw bytes; an 'I' re-tags them
      st[:syms] << sym; sym
    when 0x3b then st[:link] = true; st[:syms][_rlong(st)] || raise(ArgumentError, "bad symbol")   # ';' symbol link (no proc callback)
    when 0x22                                            # '"' string
      # Unwrapped strings are ASCII-8BIT; an enclosing 'I' with :E / :encoding
      # re-tags them.
      _reg(st, _bytes(st, _rlong(st)).force_encoding("ASCII-8BIT"))
    when 0x66                                            # 'f' Float
      s = _bytes(st, _rlong(st))
      v = case s
          when "inf" then Float::INFINITY
          when "-inf" then -Float::INFINITY
          when "nan" then Float::NAN
          else s.to_f
          end
      _reg(st, v)
    when 0x5b                                            # '[' array
      n = _rlong(st)
      raise ArgumentError, "negative length" if n < 0
      a = []; _reg(st, a)
      _elems(st, n, 1) { a << _read(st) }
      a
    when 0x7b, 0x7d                                      # '{' hash / '}' hash-with-default
      n = _rlong(st)
      raise ArgumentError, "negative length" if n < 0
      raise NoMemoryError, "failed to allocate memory" if n > HASH_ALLOC_MAX__   # CRuby sizes the table up front
      h = {}; _reg(st, h)
      h.compare_by_identity if st.delete(:cbi)          # before the entries: equal keys stay apart
      _elems(st, n, 2) { k = _read(st); h[k] = _read(st) }
      h.default = _read(st) if t == 0x7d
      h
    when 0x49                                            # 'I' ivar-wrapped
      _need(st, 1)
      if st[:s].getbyte(st[:i]) == 0x75                  # 'u' user _dump
        # CRuby attaches these ivars to the _dump payload String and only then
        # calls ::_load — that is how Time picks up its @offset / @zone.
        _byte(st)
        cls = _read0(st)
        data = _bytes(st, _rlong(st))
        offset = nil; submicro = nil; zname = nil; uiv = []; nano_num = nil; nano_den = nil
        _rlong(st).times do
          name = _read0(st); val = _read(st)
          if name == :E || name == :encoding                # the payload's encoding (CRuby's r_ivar)
            enc = name == :E ? (val ? Encoding::UTF_8 : Encoding::US_ASCII) : (Encoding.find(val) rescue nil)
            data.force_encoding(enc) if enc
            next
          end
          offset = val if name == :offset && ((Time.at(0).getlocal(val); true) rescue false)   # an invalid one is dropped (CRuby)
          submicro = val if name == :submicro
          nano_num = val if name == :nano_num
          nano_den = val if name == :nano_den
          zname = val if name == :zone
          uiv << [name, val] if name.to_s.start_with?("@")
          data.instance_variable_set(name, val) rescue nil   # :offset / :zone have no '@'
        end
        raise TypeError, "class #{cls} needs to have method '_load'" unless _const(cls).respond_to?(:_load, true)
        obj = _const(cls).__send__(:_load, data)
        if Time === obj && Integer === nano_num && Integer === nano_den && nano_den > 0
          t2 = Time.at(obj.to_i, obj.usec * 1000 + Rational(nano_num, nano_den), :nsec)   # exact, below one ns too
          obj = obj.utc? ? t2.utc : t2
        elsif Time === obj && submicro                     # restore the sub-microsecond digits
          b = submicro.bytes
          sub = ((b[0] >> 4) * 100) + ((b[0] & 0xF) * 10) + (b[1] ? (b[1] >> 4) : 0)
          if sub != 0
            t2 = Time.at(obj.to_i, Rational(obj.nsec + sub, 1000))   # exact: no Float round-trip
            obj = obj.utc? ? t2.utc : t2
          end
        end
        # The payload holds UTC fields; :offset only says which local zone to
        # show it in.  Rebuild through the integer seconds so the nanoseconds
        # stay exact (Time#- goes through a Float).
        obj = Time.at(obj.to_i, obj.nsec + (obj.instance_variable_get(:@__subns) || 0), :nsec).getlocal(offset) if Time === obj && offset && !((data.getbyte(3) || 0) & 0x40 != 0 && zname.nil?)   # the payload's UTC bit wins over :offset (CRuby)
        # A zone name rides along as the pseudo-ivar :zone.  CRuby rebuilds the
        # timezone OBJECT from it through the class's .find_timezone hook; with no
        # hook the name itself becomes #zone.
        if Time === obj && String === zname && !obj.utc?
          k = _const(cls)
          tz = (k.respond_to?(:find_timezone) ? (k.find_timezone(zname) rescue nil) : nil)
          if tz
            obj = Time.at(obj.to_i, Rational(obj.nsec, 1000)).getlocal(tz)
          else
            obj.instance_variable_set(:@__tz, zname)
          end
        end
        # a Time subclass: Time._load and the rebuilds above made a plain Time
        if Time === obj && (tk = _const(cls)).is_a?(Class) && tk < Time && !(tk === obj)
          t2 = tk.at(obj)
          z = obj.zone
          tzname = obj.instance_variable_get(:@__tz)
          obj = obj.utc? ? t2.utc : t2.getlocal(z && !(String === z) ? z : obj.utc_offset)   # a timezone object stays
          obj.instance_variable_set(:@__tz, tzname) if tzname
        end
        # The payload's real ivars belong to the rebuilt object too (CRuby's
        # rb_copy_generic_ivar in time_mload).
        uiv.each { |name, val| obj.instance_variable_set(name, val) rescue nil }
        # CRuby registers the object only here — the ivar VALUES took the link
        # ids ahead of it.
        st[:objs] << obj
        st[:nocb][obj] = true                            # ivar-wrapped _load result: link is silent
        return obj
      end
      st[:ivar_regexp] = true if st[:s].getbyte(st[:i]) == 0x2f   # its encoding ivar follows
      v = _read0(st)                                     # transparent: caller's proc sees the object
      ni = _rlong(st)
      # CRuby builds the Regexp only after its ivars (they are its source's encoding):
      # a link to it from among them finds no object yet
      ri = Regexp === v ? st.delete(:regexp_idx) : nil
      st[:objs][ri] = PENDING__ if ri
      ni.times do
        name = _ivar_name(st)
        val = _read(st)                                 # ivar name is structural; value is data
        tgt = (Regexp === v) ? v.source : v             # a Regexp keeps its encoding on its source
        if name == :E                                   # encoding marker, not a user ivar
          if Symbol === v
            v = self.__resym(st, v, val ? "UTF-8" : "US-ASCII")
          elsif tgt.respond_to?(:force_encoding)
            (tgt.force_encoding(val ? "UTF-8" : "US-ASCII") rescue nil)
          elsif !(Module === v)                         # `Ic`/`Im`: the encoding of a class / module name
            raise ArgumentError, "#{v} is not enc_capable"
          end
          next
        end
        if name == :K && Hash === v                     # ruby2_keywords mark, not a user ivar
          __r2k_mark(v) if val
          next
        end
        if name == :encoding
          if Symbol === v
            v = self.__resym(st, v, val)
            next
          end
          next if Module === v                          # a class / module name's encoding
          raise ArgumentError, "#{v} is not enc_capable" unless tgt.respond_to?(:force_encoding)
          (tgt.force_encoding(val) rescue nil)
          next
        end
        next if Symbol === v                            # a Symbol takes only its encoding (r_symreal)
        if Module === v                                 # CRuby: a class/module's own ivars are never overwritten by data
          raise TypeError, "can't override instance variable of #{v.is_a?(Class) ? 'class' : 'module'} '#{v.name}'"
        end
        begin
          v.instance_variable_set(name, val)
        rescue FrozenError
          raise                                          # a Regexp is loaded frozen (4.1)
        rescue StandardError
        end
      end
      st[:objs][ri] = v if ri
      v
    when 0x2f                                            # '/' Regexp
      src = _bytes(st, _rlong(st)).force_encoding(Encoding::BINARY)   # no :E / :encoding ivar → ASCII-8BIT, whatever the input's encoding
      # no encoding ivar: a 1.8 dump — an odd backslash before an escape 1.8 did not have is dropped (CRuby's r_object)
      src = src.gsub(/(\\+)([ghijklmopquyEFHIJKLNOPQRSTUVXY])/n) { $1.size.odd? ? $1[0...-1] + $2 : $1 + $2 } unless st.delete(:ivar_regexp)
      opt = _byte(st)
      st[:regexp_idx] = st[:reuse] || st[:objs].size
      _reg(st, Regexp.new(src, opt))
    when 0x43                                            # 'C' subclass wrapper
      idx = st[:objs].size; st[:objs] << nil
      cls = _const(_read0(st))
      st[:reuse] = idx
      st[:cbi] = true if cls == Hash && [0x7b, 0x7d].include?(st[:s].getbyte(st[:i]))
      inner = _read(st, false)   # the proc sees the subclass object, not its plain core
      if inner.is_a?(Struct) && cls.is_a?(Class) && cls <= Struct && inner.size != cls.members.size
        raise TypeError, "struct #{cls.name} not compatible (struct size differs)"
      end
      _uclass_check(cls, inner)
      obj = _reclass(cls, inner)
      st[:objs][idx] = obj
      st[:partial][obj] = true                           # an enclosing 'I' still sets its ivars: a self-link must not freeze it yet
      obj
    when 0x65                                            # 'e' extend-module wrapper
      msym = _read0(st)
      k = _const(msym)
      raise ArgumentError, "#{msym} does not refer to module" unless k.is_a?(Module)
      st[:ext] = (ext || []) + [k]                       # the wrapper is one object: the
      ext&.clear                                         # proc fires once, after the extend
      _read0(st)
    when 0x63                                            # 'c' Class
      name = _bytes(st, _rlong(st))
      k = _const(name)
      raise ArgumentError, "#{name} does not refer to class" unless k.is_a?(Class)
      _reg(st, k)
    when 0x6d                                            # 'm' Module
      name = _bytes(st, _rlong(st))
      k = _const(name)
      raise ArgumentError, "#{name} does not refer to module" if k.is_a?(Class) || !k.is_a?(Module)
      _reg(st, k)
    when 0x4d                                            # 'M' 古い形式: Class でも Module でも良い
      name = _bytes(st, _rlong(st))
      k = _const(name)
      raise ArgumentError, "#{name} does not refer to module" unless k.is_a?(Module)
      _reg(st, k)
    when 0x6f                                            # 'o' generic object
      idx = st[:objs].size; st[:objs] << nil
      cls = _read0(st)
      klass = cls == :Range ? Range : _const(cls)
      raise ArgumentError, "#{cls} does not refer to class" unless Class === klass
      if klass.is_a?(Class) && klass <= Range           # allocated first: an end may be the range itself (cyclic)
        obj = st[:objs][idx] = ALLOC.bind_call(klass)
        st[:partial][obj] = true
        ivars = {}
        _rlong(st).times { name = _read0(st); ivars[name] = _read(st) }
        init = !ivars[:excl].nil?                        # excl nil: an uninitialized Range stays uninitialized (CRuby range_loader)
        RANGE_INIT.bind_call(obj, ivars[:begin], ivars[:end], ivars[:excl]) if init
        ivars.each { |name, val| IVAR_SET.bind_call(obj, name, val) if name.start_with?("@") }
        obj.freeze if init && klass.equal?(Range)                # a Range is frozen once built (CRuby)
        return obj
      end
      if klass.equal?(Rational) || klass.equal?(Complex)   # the pre-1.9.3 ivar form (CRuby's compat loader)
        ivars = {}
        _rlong(st).times { name = _read0(st); ivars[name] = _read(st) }
        return st[:objs][idx] = klass.equal?(Rational) ? Rational(ivars[:@numerator], ivars[:@denominator])
                                                       : Complex.rect(ivars[:@real], ivars[:@image])
      end
      if klass && !(klass <= Exception) && !(klass <= Set)
        # a plain object exists before its ivars, so a back-reference inside
        # them (o.@a = [o]) finds it (CRuby allocates, then reads the ivars)
        _check_o_type(klass)
        obj = st[:objs][idx] = ALLOC.bind_call(klass)
        st[:partial][obj] = true                         # unfinished: a self-link neither freezes nor fires the proc
        __marshal_mark_plain(obj)                        # the C loader may take this class next time
        _rlong(st).times do
          name = _ivar_name(st)
          val = _read(st)
          IVAR_SET.bind_call(obj, name, val) if name.start_with?("@")   # CRuby keeps any other name as a hidden ivar
        end
        return obj
      end
      if klass                                          # Exception / Set: allocated before the ivars too,
        _check_o_type(klass)                            # so a link back to it (e.@me = e) finds it
        obj = st[:objs][idx] = ALLOC.bind_call(klass)
        st[:partial][obj] = true
      end
      ni = _rlong(st)
      ivars = {}
      ni.times { name = _read0(st); ivars[name] = _read(st) }
      if cls == :Range
        obj = Range.new(ivars[:begin], ivars[:end], ivars[:excl])
      else
        if klass <= Exception                            # :mesg/:bt/:cause are pseudo-ivars; no #initialize
          EXC_INIT.bind_call(obj, ivars[:mesg])
          _exc_with_cause(obj, ivars[:cause]) if ivars[:cause]   # sets the cause on obj itself
          obj.set_backtrace(ivars[:bt]) if ivars[:bt] && obj.respond_to?(:set_backtrace)
          ivars.each do |name, val|
            if name.to_s.start_with?("@") then obj.instance_variable_set(name, val)
            elsif (iv = EXC_PSEUDO__.key(name))        # CRuby's pseudo-ivar -> the @__ one koruby keeps
              IVAR_SET.bind_call(obj, iv, val)
              IVAR_SET.bind_call(obj, :@__has_recv, true) if name == :receiver
            elsif name == :private_call? then IVAR_SET.bind_call(obj, :@__priv_call, val)
            end
          end
        elsif klass <= Set                               # builtin Set: fill from @hash's keys (no #initialize / #add)
          if (h = ivars[:@hash]).is_a?(Hash)
            obj.compare_by_identity if h.compare_by_identity?
            SET_MERGE.bind_call(obj, h.keys)
          end
          ivars.each { |name, val| obj.instance_variable_set(name, val) unless name == :@hash }
        end
      end
      st[:objs][idx] = obj
    when 0x75                                            # 'u' user _dump
      idx = st[:objs].size; st[:objs] << nil
      cls = _read0(st)
      data = _bytes(st, _rlong(st))
      k = _const(cls)
      raise TypeError, "class #{cls} needs to have method '_load'" unless k.respond_to?(:_load, true)
      obj = k.__send__(:_load, data)
      st[:nocb][obj] = true                              # a link to a _load-built object is silent
      st[:objs][idx] = obj
    when 0x53                                            # 'S' Struct
      idx = st[:objs].size; st[:objs] << nil
      cls = _read0(st)
      n = _rlong(st)
      k = _const(cls)
      raise TypeError, "struct #{cls} not compatible (struct size differs)" if k.is_a?(Class) && k <= Range   # a T_STRUCT in CRuby, with no members to match
      raise TypeError, "class #{cls} not a struct" unless k.is_a?(Class) && (k < Struct || k < Data)
      raise TypeError, "struct #{cls} not compatible (struct size differs)" if k.members.size != n
      expected = k.members
      unless k.respond_to?(:members) && k.ancestors.include?(Data)
        # registered before its members, so one referring back to it finds it
        o = st[:objs][idx] = k.allocate
        st[:partial][o] = true
        j = 0
        _elems(st, n, 2) do
          nm = _read0(st)
          raise TypeError, "struct #{cls} not compatible (:#{nm} for :#{expected[j]})" unless nm == expected[j]
          j += 1
          v = _read(st); (o[nm] = v) rescue nil
        end
        return o
      end
      names = []; vals = []
      _elems(st, n, 2) do
        nm = _read0(st)
        raise TypeError, "struct #{cls} not compatible (:#{nm} for :#{expected[names.size]})" unless nm == expected[names.size]
        names << nm; vals << _read(st)
      end
      # CRuby fills the members directly — a user-defined #initialize must NOT
      # run.  Data has no member writer, so it goes through .new (kwargs).
      o = if k.respond_to?(:members) && k.ancestors.include?(Data)
            k.new(**names.each_with_index.to_h { |nm, j| [nm, vals[j]] })
          else
            k.allocate.tap { |x| names.each_with_index { |nm, j| (x[nm] = vals[j]) rescue nil } }
          end
      st[:objs][idx] = o
    when 0x55                                            # 'U' user marshal_dump
      idx = st[:objs].size; st[:objs] << nil
      cls = _read0(st)
      csub = cls != :Complex && cls != :Rational && (k = _const(cls)).is_a?(Class) && (k < Complex || k < Rational) ? k : nil   # a Complex / Rational subclass (CRuby keeps it)
      if cls == :Rational || cls == :Complex || csub
        data = _read(st)
        raise TypeError, "wrong argument type #{data.class} (expected Array)" unless Array === data
        raise ArgumentError, "marshaled #{cls.to_s.downcase} must have an array whose length is 2 but #{data.size}" unless data.size == 2
      end
      obj = csub ? (csub < Complex ? Complex(data[0], data[1]) : Rational(data[0], data[1])).__send__(:__with_class, csub) : case cls
            when :Rational then Rational(data[0], data[1])
            when :Complex  then Complex(data[0], data[1])
            else
              o = ALLOC.bind_call(_const(cls))
              _apply_ext(o, ext) if ext; ext&.clear
              # CRuby calls it with rb_funcall, which ignores visibility —
              # OpenStruct#marshal_load is private, so a public-only probe
              # silently built an empty object.
              raise TypeError, "instance of #{cls} needs to have method 'marshal_load'" unless _responds?(o, :marshal_load, true)
              st[:objs][idx] = o                         # before the payload: a link in it names this object (CRuby r_entry)
              data = _read(st)
              o.__send__(:marshal_load, data)
              unless data.nil? || data == true || data == false || data.is_a?(Integer) || data.is_a?(Symbol) || data.is_a?(Float)
                data.instance_variables.each do |iv|   # r_copy_ivar: the payload's own ivars the object lacks
                  o.instance_variable_set(iv, data.instance_variable_get(iv)) unless o.instance_variable_defined?(iv)
                end
              end
              o
            end
      st[:nocb][obj] = true                              # ditto for marshal_load-built objects
      st[:objs][idx] = obj
    when 0x64                                            # 'd' wrapped C pointer (_dump_data)
      name = _read0(st)
      k = _const(name)
      raise ArgumentError, "dump format error" unless DATA_CLASSES.any? { |b| k <= b }
      obj = ALLOC.bind_call(k)
      unless obj.respond_to?(:_load_data, true)
        raise TypeError, "class #{name} needs to have instance method '_load_data'"
      end
      _reg(st, obj)
      obj.send(:_load_data, _read(st))
      obj
    else
      raise ArgumentError, "dump format error(0x#{t.to_s(16)})"
    end
  end

  # An ivar / member name that is not a symbol record: CRuby's r_symbol names the type byte.
  def self._bad_symbol(st, at)
    raise ArgumentError, "dump format error for symbol(0x#{st[:s].getbyte(at).to_s(16)})"
  end
  # An ivar name; a method of its own so the recursive readers' frames stay small (deep nesting).
  def self._ivar_name(st)
    i0 = st[:i]; name = _read0(st)
    _bad_symbol(st, i0) unless Symbol === name
    name
  end

  def self._bytes(st, n)
    raise ArgumentError, "negative string size (or size too big)" if n < 0
    _need(st, n, true)
    r = st[:s].byteslice(st[:i], n)
    # a truncated stream is a data error, not a nil payload
    raise ArgumentError, "marshal data too short" if r.nil? || r.bytesize < n
    st[:i] += n
    r
  end

  def self._rlong(st)
    c = _byte(st)
    c = c - 256 if c > 127
    return 0 if c == 0
    if c > 0
      return c - 5 if c >= 5          # 5..127 → value 0..122
      n = 0                           # c in 1..4 → that many little-endian bytes
      c.times { |k| n |= _byte(st) << (8 * k) }
      n
    else
      return c + 5 if c <= -5         # -128..-5 → value -123..0
      cnt = -c                        # c in -4..-1 → that many bytes
      n = -1
      cnt.times { |k| n &= ~(0xff << (8 * k)); n |= _byte(st) << (8 * k) }
      n
    end
  end
  # CRuby's Marshal exposes only dump / load / restore; the rest is machinery.
  private_class_method(*%i[
    __resym _bad_symbol _ivar_name _anon_label _bignum _byte _bytes _check_o_type _class_name _const _dump _dump0 _dump_array
    _dump_class _dump_data _dump_exception _dump_generic _dump_hash _dump_ivars _dump_named
    _dump_regexp _dump_string _dump_struct _dump_udump _dump_udump0 _dump_umarshal _dump_val _enc_marker
    _exc_with_cause _float_str _klass _long _need _raise_if_undumpable _undump_verdict _responds? _read _read0 _read_body _read_body1 _extend _apply_ext
    _reclass _reg _rlong _str_enc_marker _symdump _time_zone_name _uclass_check _udump_route? _user_marshal?
    _wrap_prefix _write_enc
  ])
  private_constant(*(constants - %i[MAJOR_VERSION MINOR_VERSION]))   # the dumper's own tables: CRuby's Marshal has only these two
end
