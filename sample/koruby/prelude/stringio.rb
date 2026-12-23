# StringIO — an in-memory IO-alike backed by a String buffer + read position.
# Pure Ruby (the real stdlib StringIO is C); covers the read/write API incl.
# mode tracking (closed_read?/closed_write?), pos-aware writes, ungetc,
# sysread/readpartial/nonblock variants and lineno.
class StringIO
  VERSION = "3.2.3" unless const_defined?(:VERSION)   # CRuby master d27a3823fe; rubyspec gates the paragraph mode on 3.2.1
  include Enumerable

  # Integer modes (File::RDONLY etc.), same bits CRuby uses.
  MODE_RDONLY__ = 0
  MODE_WRONLY__ = 1
  MODE_RDWR__   = 2
  MODE_APPEND__ = 1024
  MODE_TRUNC__  = 512

  def initialize(*args, **opts)
    raise ArgumentError, "wrong number of arguments (given #{args.length}, expected 0..2)" if args.length > 2
    no_string = args.empty?
    string = no_string ? +"" : args[0]
    mode = args.length > 1 ? args[1] : nil
    null_dev = string.nil? && !no_string      # StringIO.new(nil): /dev/null (reads see EOF, writes vanish)
    string = +"" if null_dev
    @__null = null_dev
    unless string.is_a?(String)
      string = Kernel.__string_value(string)
    end
    @__buf = string
    if mode.nil? && opts.key?(:mode)                      # StringIO.new(str, mode: "r")
      mode = opts[:mode]
      if mode.is_a?(String)                               # CRuby master ignores every encoding spelling when the mode is a keyword
        mode = mode.sub(/:.*\z/m, "").delete("bt")
        opts = opts.reject { |k, _| k == :encoding || k == :external_encoding || k == :internal_encoding || k == :binmode || k == :textmode }
      end
    end
    truncate_int = false
    mode = mode.to_i if mode.is_a?(Float)                 # NUM2INT truncates
    if mode.is_a?(Integer)                                # File::RDONLY / WRONLY | TRUNC / ...
      acc = mode & 3
      m = acc == MODE_WRONLY__ ? "w" : acc == MODE_RDWR__ ? "r+" : "r"
      m = "w" if (mode & MODE_TRUNC__) != 0 && acc != MODE_RDONLY__
      m = "a" if (mode & MODE_APPEND__) != 0 && acc != MODE_RDONLY__
      m += "+" if acc == MODE_RDWR__ && !m.include?("+")
      truncate_int = (mode & MODE_TRUNC__) != 0
      mode = m
      @int_mode__ = true      # an Integer mode never truncates on its own
    elsif !mode.nil? && !mode.is_a?(String)
      unless mode.respond_to?(:to_str)
        raise TypeError, "no implicit conversion of #{Kernel.__cname(mode)} into String"
      end
      mode = mode.to_str
    end
    keep_enc = !no_string && !null_dev && mode.nil?       # no mode: CRuby pins the io's encoding to the string's at open (#string= keeps it)
    mode ||= string.frozen? ? "r" : "r+"
    mode = mode.to_s
    # CRuby refuses a spelling given both in the mode string and as a keyword
    if mode.include?(":") && (opts.key?(:encoding) || opts.key?(:external_encoding) ||
                              opts.key?(:internal_encoding))
      raise ArgumentError, "encoding specified twice"
    end
    if (mode.include?("b") || mode.include?("t")) &&
       (opts.key?(:binmode) || opts.key?(:textmode))
      raise ArgumentError, "binmode specified twice"
    end
    if opts[:binmode] && opts[:textmode]
      raise ArgumentError, "both textmode and binmode specified"
    end
    enc_spec = nil
    if (colon = mode.index(":"))
      enc_spec = mode[(colon + 1)..]
      mode = mode[0, colon]
    end
    unless mode.match?(/\A(?:[rwa][+bt]*|w[+bt]*x[+btx]*)\z/) && !(mode.include?("b") && mode.include?("t"))   # rb_io_modestr_fmode
      raise ArgumentError, "invalid access mode #{mode}"
    end
    enc_spec ||= opts[:encoding] || opts[:external_encoding]
    bin_kw = opts[:binmode] && !mode.include?("b")    # binmode: true as a keyword
    mode += "b" if bin_kw
    @__append = mode.start_with?("a")
    plus = mode.include?("+")
    @__readable = plus || mode.start_with?("r")
    @__writable = plus || mode.start_with?("w") || @__append
    if @__buf.frozen? && @__writable
      # CRuby refuses a frozen backing string for a writable StringIO
      raise Errno::EACCES
    end
    if @__buf.frozen? && truncate_int
      raise FrozenError, "can't modify frozen String: #{@__buf.inspect}"
    end
    @__buf.clear if (mode.start_with?("w") && !@int_mode__) || truncate_int
    # "bom|utf-8" asks that a leading BOM be honoured (and skipped) on read; with
    # no BOM the named encoding stands.  CSV.open sets this for every StringIO.
    bom_spec = enc_spec.is_a?(String) && enc_spec.downcase.start_with?("bom|")
    enc_spec = enc_spec[4..] if bom_spec
    @__enc = nil                                       # the mode's encoding; #set_encoding / #binmode set it too
    if enc_spec                                     # "w:ISO-8859-1" / encoding: keyword (a name or an Encoding)
      @__enc = enc_spec.is_a?(Encoding) ? enc_spec : Encoding.find(enc_spec.to_s.split(":").first)
      if @__readable && !mode.include?("b") && !@__enc.ascii_compatible?
        raise ArgumentError, "ASCII incompatible encoding needs binmode"
      end
    elsif mode.include?("b") && !(bin_kw && keep_enc)   # CRuby: binmode: true with no mode argument leaves the string's encoding
      @__enc = Encoding::BINARY
    elsif keep_enc
      @__enc = @__buf.encoding
    elsif no_string
      @__buf.force_encoding(Encoding.default_external)   # only the implicit "" buffer
    end
    @__buf.force_encoding(@__enc) if @__enc && !@__buf.frozen? && @__buf.encoding != @__enc   # CRuby leaves a frozen buffer alone; the same label is no write (a chilled literal stays chilled)
    @__st ||= [0, 0]                  # [pos, lineno]: kept apart from the object so a frozen one still reads; dup / clone share it (CRuby's ptr)
    @__st[0] = 0
    @__st[1] = 0
    @__closed_read = false
    @__closed_write = false
    set_encoding_by_bom if bom_spec && !@__buf.frozen?
    if block_given?
      warn "warning: StringIO::new() does not take block; use StringIO::open() instead"
    end
    extend NullDevice__ if null_dev
    self
  end

  # The null device: an empty buffer under the normal methods, with these told apart (#string= / #reopen give it a string, ending it).
  module NullDevice__
    def read(len = nil, buf = nil) = @__null ? (len == 0 ? +"" : nil) : super
    def write(*a) = @__null ? 0 : super
    def syswrite(*a) = @__null ? 0 : super
    def write_nonblock(*a, **k) = @__null ? 0 : super
    def string = @__null ? nil : super
    def external_encoding = @__null ? @__enc : super   # nil until binmode / set_encoding gives one
    def truncate(n) = @__null ? (__to_int(n) < 0 ? raise(Errno::EINVAL, "negative length") : false) : super
    def string=(s)
      r = super
      @__null = false
      r
    end
    def reopen(*a)
      r = super
      @__null = false
      r
    end
  end

  # CRuby's StringIO#inspect is the bare Object#to_s form (never the buffer).
  def inspect = to_s

  def initialize_copy(orig)
    return self if equal?(orig)
    __check_frozen
    unless orig.is_a?(StringIO)                  # rb_convert_type(orig, "StringIO", "to_strio")
      raise TypeError, "can't convert #{orig.nil? ? "nil" : Kernel.__cname(orig)} into StringIO" unless orig.respond_to?(:to_strio)
      orig = orig.to_strio
      raise TypeError, "can't convert to StringIO (#to_strio gives #{orig.class})" unless orig.is_a?(StringIO)
    end
    # share the other's state (CRuby copies the pointer to it): the string, mode flags and [pos, lineno]
    %i[@__buf @__null @__enc @__st @__closed_read @__closed_write @__readable @__writable @__append @__w0 @int_mode__].each do |iv|
      instance_variable_set(iv, orig.instance_variable_get(iv)) if orig.instance_variable_defined?(iv)
    end
    self
  end

  def string; @__buf; end
  def string=(s)
    __check_frozen
    unless s.is_a?(String)                     # #to_str-coercible, else TypeError; the state is untouched when it fails (CRuby converts first)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(s)} into String" unless s.respond_to?(:to_str)
      s = s.to_str
      raise TypeError, "no implicit conversion into String" unless s.is_a?(String)
    end
    @__w0 = @__writable if @__w0.nil?                       # the mode given at open; a frozen string only masks it
    @__buf = s; @__st[0] = 0; @__st[1] = 0                  # closed_read? / closed_write? stay as they were (CRuby sets only the permitted modes)
    @__writable = @__w0 && !s.frozen?
    s
  end
  def size;  @__buf.bytesize; end
  alias length size
  def pos;    @__st[0]; end
  def pos=(n)
    __check_frozen
    n = __to_int(n)
    raise RangeError, "bignum too big to convert into 'long'" if n >= 2**63 || n < -2**63
    raise Errno::EINVAL if n < 0
    @__st[0] = n
  end
  alias tell pos
  def rewind; __check_frozen; @__st[0] = 0; @__st[1] = 0; 0; end
  def eof?;    __check_readable_mode; @__st[0] >= @__buf.bytesize; end
  alias eof eof?
  def lineno; @__st[1]; end
  def lineno=(v)
    __check_readable                   # before the conversion, and again after it (it may close this io)
    n = __to_int(v)
    raise RangeError, "bignum too big to convert into 'long'" if n >= 2**63 || n < -2**63
    __check_readable
    @__st[1] = n
    v                                  # #send gives back the argument as passed, not its conversion
  end
  def fileno; nil; end
  def pid; nil; end
  def tty?; false; end
  alias isatty tty?
  def flush; self; end
  def fsync; 0; end
  def sync; true; end
  def sync=(v); v; end
  def fcntl(*)
    raise NotImplementedError, "fcntl() function is unimplemented on this machine"
  end
  # CRuby's #binmode also relabels a writable buffer as BINARY.
  def binmode
    __check_frozen
    @__enc = Encoding::BINARY
    @__buf.force_encoding(Encoding::BINARY) if @__writable && !@__buf.frozen?
    self
  end
  def internal_encoding; nil; end
  def external_encoding; @__enc || @__buf.encoding; end

  def close; __check_frozen; @__closed_read = true; @__closed_write = true; nil; end
  def close_read
    __check_frozen
    raise IOError, "closing non-duplex IO for reading" unless @__readable
    @__closed_read = true
    nil
  end
  def close_write
    __check_frozen
    raise IOError, "closing non-duplex IO for writing" unless @__writable
    @__closed_write = true
    nil
  end
  def closed?; (!@__readable || @__closed_read) && (!@__writable || @__closed_write); end
  def closed_read?;  !@__readable || @__closed_read; end
  def closed_write?; !@__writable || @__closed_write; end

  def reopen(*args)
    __check_frozen
    raise ArgumentError, "wrong number of arguments (given #{args.length}, expected 0..2)" if args.length > 2
    other = args.empty? ? +"" : args[0]
    mode = args.length > 1 ? args[1] : nil
    # one non-String argument is converted with #to_strio, never #to_str (CRuby)
    if !other.is_a?(StringIO) && !other.is_a?(String) && mode.nil?
      raise TypeError, "can't convert #{Kernel.__cname(other)} into StringIO" unless other.respond_to?(:to_strio)
      other = other.to_strio
      unless other.is_a?(StringIO)
        raise TypeError, "can't convert to StringIO (#to_strio gives #{other.class})"
      end
    end
    if other.is_a?(StringIO)
      @__buf = other.string
      @__st[0] = other.pos
      @__readable = !other.closed_read?
      @__writable = !other.closed_write?
      @__append = false
    else
      unless other.nil? || other.is_a?(String)         # nil (with a mode): the null device
        unless other.respond_to?(:to_str)
          raise TypeError, "no implicit conversion of #{Kernel.__cname(other)} into String"
        end
        other = other.to_str
      end
      saved = %i[@__buf @__null @__enc @__readable @__writable @__append @__w0 @int_mode__].map { |iv| [iv, instance_variable_get(iv)] }
      st = @__st.dup
      begin
        initialize(other, mode || (other.frozen? ? "r" : "r+"))
      rescue Exception => e
        modes = [@__readable, @__writable, @__append]
        saved.each { |iv, v| instance_variable_set(iv, v) }   # a refused reopen leaves this io as it was (CRuby)
        @__readable, @__writable, @__append = modes if e.is_a?(Errno::EACCES)   # except the permitted modes, which CRuby has set by then
        @__st[0], @__st[1] = st
        raise
      end
    end
    @__closed_read = false
    @__closed_write = false
    @__st[1] = 0
    self
  end

  # #to_int / #to_str coercion, exactly once per call (CRuby's Check_Type path).
  def __to_int(v, what = nil)
    return v if v.is_a?(Integer)
    raise TypeError, "no implicit conversion of #{v.nil? ? "nil" : v.equal?(true) ? "true" : v.equal?(false) ? "false" : v.class} into #{what || "Integer"}" unless v.respond_to?(:to_int)
    r = v.to_int
    raise TypeError, "can't convert #{Kernel.__cname(v)} into Integer (#{Kernel.__cname(v)}#to_int gives #{Kernel.__cname(r)})" unless r.is_a?(Integer)
    r
  end
  def __to_str(v)
    return v if v.is_a?(String)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String" unless v.respond_to?(:to_str)
    r = v.to_str
    raise TypeError, "can't convert #{Kernel.__cname(v)} into String (#{Kernel.__cname(v)}#to_str gives #{Kernel.__cname(r)})" unless r.is_a?(String)
    r
  end
  private :__to_int, :__to_str

  # the state itself, not #closed_read? / #closed_write?: a subclass may undef those (fakefs)
  def __check_readable
    __check_frozen                      # a frozen StringIO cannot read either (CRuby master); #eof? / #pread only look at the mode
    raise IOError, "not opened for reading" if !@__readable || @__closed_read
  end
  def __check_readable_mode
    raise IOError, "not opened for reading" if !@__readable || @__closed_read
  end
  def __check_frozen
    raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?   # before any change
  end
  def __check_writable
    __check_frozen
    raise IOError, "not opened for writing" if !@__writable || @__closed_write
    raise IOError, "not modifiable string" if @__buf.frozen?   # the string was frozen after the StringIO was made
  end
  private :__check_readable, :__check_readable_mode, :__check_writable, :__check_frozen

  def seek(amount, whence = 0)
    __check_frozen
    raise IOError, "closed stream" if closed?
    conv = !amount.is_a?(Integer) || !(whence.nil? || whence.is_a?(Integer) || whence.is_a?(Symbol))   # only a #to_int can run Ruby code
    amount = __to_int(amount)
    raise RangeError, "bignum too big to convert into 'long'" if amount >= 2**63 || amount < -2**63
    whence = whence.nil? ? 0 : (whence.is_a?(Symbol) && {SET: 0, CUR: 1, END: 2}[whence]) || __to_int(whence)   # :SET / :CUR / :END
    raise Errno::EINVAL, "invalid whence" unless (0..2).cover?(whence)
    raise IOError, "closed stream" if conv && (!@__readable || @__closed_read) && (!(@__w0.nil? ? @__writable : @__w0) || @__closed_write)   # a conversion may have closed this io: CRuby's CLOSED, which ignores a frozen string's mask
    np = case whence
         when 1 then @__st[0] + amount
         when 2 then @__buf.bytesize + amount
         else        amount
         end
    raise Errno::EINVAL if np < 0                 # a failed seek leaves the position
    @__st[0] = np
    0
  end

  # ---- writing (pos-aware; append mode writes at the end) -------------------

  # Splice bytes into @__buf at a BYTE offset.  String#[]= counts characters, so
  # the buffer is relabelled BINARY for the duration; that also keeps a write of
  # foreign bytes from raising Encoding::CompatibilityError.
  # CRuby keeps the caller buffer's encoding on a sized read; #replace adopts
  # the source's, so put it back.
  private def __fill_buf(buf, str)
    enc = buf.encoding
    buf.replace(str)
    buf.force_encoding(enc)
    buf
  end
  # Appending at the end is rb_str_buf_append in CRuby: an ASCII-only buffer takes
  # the encoding of a non-ASCII string (US-ASCII "" << "あ" becomes UTF-8).
  private def __adopt_encoding(s)
    be = @__buf.encoding; se = s.encoding
    return if be == se || be == Encoding::BINARY || se == Encoding::BINARY
    return unless be.ascii_compatible? && se.ascii_compatible?
    @__buf.force_encoding(se) if !s.ascii_only? && @__buf.ascii_only?
  end

  private def __bsplice(pos, s)
    enc = @__buf.encoding
    @__buf.force_encoding(Encoding::BINARY)
    begin
      @__buf[pos, s.bytesize] = s.b
    ensure
      @__buf.force_encoding(enc)
    end
  end

  # CRuby converts a written String to the external encoding; a BINARY or
  # US-ASCII operand, or a conversion it cannot perform, is stored verbatim.
  private def __transcode(s)
    enc = external_encoding
    senc = s.encoding
    return s if enc.nil? || enc == senc ||
                enc == Encoding::BINARY || enc == Encoding::US_ASCII || senc == Encoding::BINARY ||   # strio_write: no conversion into BINARY / US-ASCII
                senc == Encoding::US_ASCII
    begin
      s.encode(enc)
    rescue StandardError                        # no conversion: a valid non-ASCII string is incompatible (CRuby); a broken one is stored verbatim (CRuby raises, todo: koruby's Kernel#p writes such strings)
      raise Encoding::CompatibilityError, "incompatible character encodings: #{enc} and #{senc}" if s.valid_encoding? && !s.ascii_only?
      s.dup.force_encoding(enc)
    end
  end

  def write(*args)
    return 0 if args.empty?                    # CRuby checks the mode only when there is something to write
    __check_writable
    n = 0
    args.each do |a|
      s = a.is_a?(String) ? a : a.to_s
      s = __obj_info(a) unless s.is_a?(String)   # a #to_s that isn't a String: rb_any_to_s
      next if s.empty?
      s = __transcode(s)
      __adopt_encoding(s) if @__append || @__st[0] == @__buf.bytesize
      if @__append
        __bsplice(@__buf.bytesize, s)
      else
        __bsplice(@__buf.bytesize, "\0" * (@__st[0] - @__buf.bytesize)) if @__st[0] > @__buf.bytesize
        __bsplice(@__st[0], s)
      end
      @__st[0] = @__append ? @__buf.bytesize : @__st[0] + s.bytesize
      n += s.bytesize
    end
    n
  end
  def syswrite(s); write(s); end
  def write_nonblock(s, exception: true); write(s); end

  def <<(obj)
    write(obj)
    self
  end

  def print(*args)
    args = [$_] if args.empty?                    # CRuby: no arguments prints $_
    ofs = $,                                      # CRuby: the output field separator goes between arguments
    args.each_with_index { |a, i| write(ofs) if ofs && i > 0; write(a.nil? ? "" : a) }
    write($\) if $\
    nil
  end

  def printf(fmt, *args)
    write(sprintf(fmt, *args))
    nil
  end

  # IO#putc と同じ規則: String は先頭 1 文字、他は #to_int したバイト値。
  def putc(ch)
    if ch.is_a?(String)
      c = ch[0]
      __check_writable
      write(c) if c
    elsif ch.nil?
      raise TypeError, "no implicit conversion of nil into Integer"
    elsif ch.is_a?(Numeric) || ch.respond_to?(:to_int, true)
      if ch.is_a?(Float) && (!ch.finite? || ch >= 2**63 || ch < -(2**63))   # NUM2LONG
        raise RangeError, "float #{format('%-.10g', ch)} out of range of integer"
      end
      n = ch.is_a?(Numeric) ? ch.to_int : ch.__send__(:to_int)   # rb_to_int ignores visibility
      raise RangeError, "bignum too big to convert into 'long'" if n.is_a?(Integer) && (n >= 2**63 || n < -(2**63))
      __check_writable                                # after the conversion (CRuby)
      write((n & 0xff).chr)
    else
      raise TypeError, "no implicit conversion of #{ch.equal?(true) || ch.equal?(false) ? ch.inspect : ch.class} into Integer"
    end
    ch
  end

  def puts(*args)
    return write("\n") && nil if args.empty?
    __puts_each(args, [])
    nil
  end

  # `seen` carries the Arrays currently being printed so a self-recursive one
  # renders as "[...]" instead of recursing forever (CRuby).
  private def __puts_each(args, seen)
    args.each do |a|
      ary = ::IO.__send__(:__puts_array, a)
      if ary
        if seen.any? { |s| s.equal?(a) }
          instance_of?(StringIO) ? write("[...]\n") : __puts_writev("[...]")
        else
          seen.push(a)
          begin
            __puts_each(ary, seen)                  # an empty Array writes nothing (CRuby)
          ensure
            seen.pop
          end
        end
        next
      end
      s = nil.equal?(a) ? "" : a
      unless ::String === s
        t = s.__send__(:to_s)
        s = ::String === t ? t : __obj_info(a)     # a #to_s that isn't a String
      end
      if instance_of?(StringIO)
        write(s)
        write("\n") unless __ends_nl?(s)
      else
        __puts_writev(s)
      end
    end
  end

  # rb_str_end_with_asciichar: a "\n" test that is a character test in UTF-16 / UTF-32 too (end_with? raises there)
  private def __ends_nl?(s)
    return s.end_with?("\n") if s.encoding.ascii_compatible?
    s.b.end_with?("\n".encode(s.encoding).b)
  end

  # rb_io_writev: a subclass's #write sees write(line, "\n") in one call (an arity-1 #write gets them one by one)
  private def __puts_writev(s)
    if s.empty?
      write("\n")
    elsif __ends_nl?(s)
      write(s)
    elsif method(:write).arity == 1
      write(s)
      write("\n")
    else
      write(s, "\n")
    end
  end

  # CRuby falls back to the address-only form of #inspect (no ivars).
  private def __obj_info(o) = ::Kernel.instance_method(:to_s).bind_call(o)   # rb_any_to_s

  def truncate(n)
    n = __to_int(n)                                 # the conversion comes first (CRuby)
    __check_writable
    raise Errno::EINVAL, "negative length" if n < 0
    cur = @__buf.bytesize
    if n != cur   # by bytes: a cut inside a character leaves the broken tail (CRuby)
      enc = @__buf.encoding
      @__buf.force_encoding(Encoding::BINARY)
      n < cur ? @__buf.slice!(n, cur - n) : @__buf << ("\0" * (n - cur))
      @__buf.force_encoding(enc)
    end
    0
  end

  # ---- reading --------------------------------------------------------------
  # pread(maxlen, offset, outbuf = nil): read at offset without moving the position (binary)
  def pread(maxlen, offset, outbuf = nil)
    maxlen = __to_int(maxlen)
    raise ArgumentError, "negative string size (or size too big): #{maxlen}" if maxlen < 0
    offset = __to_int(offset)
    outbuf = __to_str(outbuf) unless outbuf.nil?
    __check_readable_mode                           # after the conversions (CRuby)
    raise Errno::EINVAL, "pread: Invalid offset argument: #{offset}" if offset < 0
    if maxlen == 0
      return outbuf ? outbuf.replace("") : +""
    end
    raise EOFError, "end of file reached" if offset >= @__buf.bytesize
    chunk = @__buf.byteslice(offset, maxlen).b
    outbuf ? outbuf.replace(chunk) : chunk
  end

  def read(length = nil, outbuf = nil)
    if length.nil?
      __check_readable                               # no length: readability first, then the buffer's conversion (CRuby)
      unless outbuf.nil?
        outbuf = __to_str(outbuf)
        __check_readable                             # the conversion may close this io (CRuby)
      end
    else
      length = __to_int(length)
      raise RangeError, "bignum too big to convert into 'long'" if length.bit_length > 63   # NUM2LONG
      raise ArgumentError, "negative length #{length} given" if length < 0   # before outbuf's to_str (CRuby)
      outbuf = __to_str(outbuf) unless outbuf.nil?
      __check_readable                               # after the conversions (CRuby)
    end
    if length
      if eof?                                        # at EOF the buffer is emptied even for nil (CRuby)
        outbuf&.clear                                  # clear keeps the buffer's encoding (replace("") would take UTF-8)
        return length == 0 ? (outbuf || String.new) : nil   # String.new: a binary result (CRuby)
      end
      if outbuf                                      # straight into the buffer: no String per read (zip_kit)
        outbuf.__send__(:__copy_bytes, @__buf, @__st[0], length > @__buf.bytesize ? @__buf.bytesize : length)   # a bignum length is not a fixnum
        @__st[0] += outbuf.bytesize
        return outbuf
      end
      r = (@__buf.byteslice(@__st[0], length) || "").dup.force_encoding(Encoding::BINARY)  # a sized read is binary (CRuby)
    else
      r = @__buf.byteslice(@__st[0], @__buf.bytesize - @__st[0]) || ""
      r.force_encoding(@__enc) if @__enc && r.encoding != @__enc   # a frozen buffer keeps its own label
    end
    @__st[0] += r.bytesize
    return r unless outbuf
    __fill_buf(outbuf, r)
    outbuf.force_encoding(r.encoding) if length.nil?   # read(nil, buf) relabels buf with the io's encoding (CRuby)
    outbuf
  end

  # sysread / readpartial / read_nonblock share this body and read through __strio_read:
  # none dispatches to a subclass's override (fakefs aliases sysread to its read)
  def __sysread(length = nil, outbuf = nil)
    if length.nil?                                  # as #read: no length checks readability first, else the conversions come first (CRuby)
      __check_readable
      unless outbuf.nil?
        outbuf = __to_str(outbuf)
        __check_readable                             # the conversion may close this io (CRuby)
      end
    else
      length = __to_int(length)
      raise ArgumentError, "negative length #{length} given" if length < 0
      outbuf = __to_str(outbuf) unless outbuf.nil?
      __check_readable
    end
    return (outbuf ? outbuf.clear : (length.nil? ? "" : String.new)) if (length.nil? || length == 0) && eof?
    if eof?
      outbuf.replace("") if outbuf              # CRuby empties the buffer before raising
      raise EOFError, "end of file reached"
    end
    r = __strio_read(length, outbuf)
    outbuf ? __fill_buf(outbuf, r) : r
  end
  alias __strio_read read
  private :__strio_read, :__sysread
  def sysread(length = nil, outbuf = nil) = __sysread(length, outbuf)
  def readpartial(length = nil, outbuf = nil) = __sysread(length, outbuf)
  def read_nonblock(length, outbuf = nil, exception: true)
    if eof? && !exception
      return nil
    end
    __sysread(length, outbuf)
  end

  def getc
    __check_readable
    return nil if eof?
    # @__st[0] is a BYTE offset; String#[] indexes by character, so slice by bytes
    # and take the first character of the slice (max 4 bytes covers UTF-8).
    ch = @__buf.byteslice(@__st[0], 4).to_s
    ch.force_encoding(@__enc) if @__enc && ch.encoding != @__enc
    ch = ch[0]
    return nil if ch.nil?
    @__st[0] += ch.bytesize
    ch
  end

  def readchar
    c = getc
    raise EOFError, "end of file reached" if c.nil?
    c
  end

  def readbyte
    b = getbyte
    raise EOFError, "end of file reached" if b.nil?
    b
  end

  def getbyte
    __check_readable
    return nil if eof?
    b = @__buf.getbyte(@__st[0])
    @__st[0] += 1
    b
  end

  # CRuby's strio_unget_bytes: put the bytes back at @__st[0], growing the buffer
  # (and shifting the tail right) when there is not enough room in front of it.
  private def __unget_bytes(s)
    cl = s.bytesize
    return nil if cl == 0                            # nothing to push back: the buffer is not extended up to pos (CRuby)
    len = @__buf.bytesize
    pos = @__st[0]
    if cl > pos
      ex = cl - (pos < len ? pos : len)
      tail = @__buf.byteslice(pos, len - pos) if pos < len
      __bsplice(len, "\0" * ex)
      __bsplice(cl, tail) if tail
      pos = 0
    else
      __bsplice(len, "\0" * (pos - len)) if pos > len
      pos -= cl
    end
    __bsplice(pos, s)
    @__st[0] = pos
    nil
  end

  def ungetc(ch)
    __check_readable
    raise IOError, "not modifiable string" if @__buf.frozen?
    return nil if ch.nil?
    if ch.is_a?(Integer)                            # a codepoint of the string's encoding (rb_enc_uint_chr's messages)
      raise RangeError, "integer #{ch} too big to convert to 'int'" if ch > 0x7fffffff
      raise RangeError, "integer #{ch} too small to convert to 'int'" if ch < -0x80000000
      cp = ch & 0xffffffff
      s = cp.__send__(:__mbcput, @__buf.encoding) || (cp < 0x100 ? cp.chr : cp.chr(@__buf.encoding))   # rb_enc_mbcput's bytes; no rule: Integer#chr
    else
      s = __to_str(ch)
      __check_readable                               # the conversion may close or reopen this io (CRuby)
      raise IOError, "not modifiable string" if @__buf.frozen?
      enc = @__enc || @__buf.encoding            # converted to the io's encoding when it can be (CRuby)
      if s.encoding != enc && enc != Encoding::BINARY
        s = (s.encode(enc) rescue s)
      end
    end
    __unget_bytes(s)
  end
  def ungetbyte(b)
    __check_readable
    raise IOError, "not modifiable string" if @__buf.frozen?
    return nil if b.nil?
    b = b.is_a?(Integer) ? (b & 0xff).chr(Encoding::BINARY) : __to_str(b)
    __check_readable                                 # the conversion may close or reopen this io (CRuby)
    raise IOError, "not modifiable string" if @__buf.frozen?
    __unget_bytes(b)
  end

  # Coerce the (sep, limit) pair once — #each_line must not re-run a #to_str /
  # #to_int conversion per line.
  private def __line_args(sep, limit)
    if !sep.nil? && !sep.is_a?(String) && limit.nil?
      # one non-String argument: a separator only if it is String-like,
      # otherwise it is the limit (CRuby's rb_io_getline_prepare)
      str = sep.respond_to?(:to_str) ? String.try_convert(sep) : nil   # to_str answering nil: it is the limit (rb_check_string_type)
      if str
        sep = str
      else
        limit = sep
        sep = $/
      end
    elsif !sep.nil? && !sep.is_a?(String)
      sep = Kernel.__string_value(sep)              # a #to_str answering nil / a non-String is "can't convert"
    end
    if !limit.nil?
      unless limit.is_a?(Integer)
        raise TypeError, "no implicit conversion of #{Kernel.__cname(limit)} into Integer" unless limit.respond_to?(:to_int)
        limit = limit.to_int
      end
      raise RangeError, "bignum too big to convert into 'long'" if limit.bit_length > 63   # NUM2LONG
    end
    limit = nil if limit && limit < 0               # a negative limit means "no limit"
    if sep && @__buf
      enc_io = @__enc || @__buf.encoding            # CRuby's prepare_getline_args: the separator must be in the io's encoding
      if sep.encoding != enc_io && (!sep.ascii_only? || (sep.bytesize > 0 && !enc_io.ascii_compatible?))
        __check_readable                              # readability is checked before the separator's encoding (CRuby)
        unless @__null                                # the null device has no string to compare with
          raise ArgumentError, "encoding mismatch: #{enc_io.name} IO with #{sep.encoding.name} RS" unless sep.equal?($/)
          sep = "\n".encode(enc_io)
        end
      end
    end
    [sep, limit]
  end

  # One line with already-coerced arguments; does NOT touch $_ (#each_line and
  # friends leave it alone, only #gets/#readline set it).
  # limit counts bytes, moved on to the end of a character cut in half (rb_enc_right_char_head)
  private def __limit_cut(line, limit)
    return line if line.bytesize <= limit
    cut = limit
    if line.valid_encoding?
      cut += 1 while cut < line.bytesize && !line.byteslice(0, cut).valid_encoding?
    end
    line.byteslice(0, cut)
  end

  private def __getline(sep, limit, chomp)
    __check_readable
    return nil if @__null && limit == 0               # the null device has no line, not even an empty one (CRuby)
    return (+"").force_encoding(@__enc || @__buf.encoding) if limit == 0   # no line is read: lineno stays (CRuby)
    return nil if eof?
    if sep.nil?
      line = @__buf.byteslice(@__st[0], @__buf.bytesize - @__st[0])   # not #read(limit): that one is binary and cuts characters
      line = __limit_cut(line, limit) if limit
      @__st[0] += line.bytesize
    elsif sep == ""                                 # paragraph mode
      rest = @__buf.byteslice(@__st[0], @__buf.bytesize - @__st[0])
      rest = __limit_cut(rest, limit) if limit        # CRuby clips the window to limit before skipping the leading newlines
      rest = rest.b                                   # bytewise (memchr), also in UTF-16 / UTF-32
      n = rest.bytesize
      lead = 0
      lead += 1 while lead < n && rest.getbyte(lead) == 10   # leading "\n"s are skipped, not "\r\n" (CRuby master)
      if lead == n                                    # only blank lines left: no paragraph, the position moves past them (also past limit)
        @__st[0] += 1 while @__st[0] < @__buf.bytesize && @__buf.getbyte(@__st[0]) == 10
        return nil
      end
      i = rest.index("\n\n", lead)
      line = rest.byteslice(lead, i ? i + 2 - lead : n - lead)
      @__st[0] += lead + line.bytesize
      @__st[0] += 1 while @__st[0] < @__buf.bytesize && @__buf.getbyte(@__st[0]) == 10   # the extra newlines are read but not returned
      para_chomped = chomp && line.end_with?("\n\n") ? line.byteslice(0, line.bytesize - 2) : line   # chomp drops the "\n\n" only
      line.force_encoding(@__buf.encoding)
      para_chomped.force_encoding(@__buf.encoding)
    else
      i = __byte_find(@__buf, sep, @__st[0])              # bytewise, like CRuby's strio_getline (UTF-16 at an odd offset)
      stop = i ? i + sep.bytesize : @__buf.bytesize
      line = @__buf.byteslice(@__st[0], stop - @__st[0])
      line = __limit_cut(line, limit) if limit
      has_sep = i && line.bytesize == stop - @__st[0]
      @__st[0] += line.bytesize
    end
    @__st[1] += 1
    line.force_encoding(@__enc) if @__enc && line.encoding != @__enc   # the io's encoding labels what it returns, not the buffer's
    return line unless chomp
    if sep == ""                                    # paragraph mode
      para_chomped.force_encoding(@__enc) if @__enc && para_chomped.encoding != @__enc
      return para_chomped
    end
    return line if sep.nil?                         # a slurp read has no separator to chomp (CRuby)
    if sep.bytesize == 1                            # one-byte separator: a "\r" before it goes too (CRuby)
      return line unless has_sep
      return line.byteslice(0, line.bytesize - (line.bytesize >= 2 && line.getbyte(-2) == 13 ? 2 : 1))
    end
    has_sep ? line.byteslice(0, line.bytesize - sep.bytesize) : line.delete_suffix(sep)
  end

  def gets(sep = $/, limit = nil, chomp: false)
    sep, limit = __line_args(sep, limit)
    $_ = __getline(sep, limit, chomp)               # CRuby: #gets sets $_
  end

  def readline(sep = $/, limit = nil, chomp: false)
    line = gets(sep, limit, chomp: chomp)           # gets first: it sets $_ (nil at EOF) and converts the arguments (CRuby)
    raise EOFError, "end of file reached" if line.nil?
    line
  end

  def each_line(sep = (sep_dflt = true; $/), limit = (limit_dflt = true; nil), chomp: (chomp_dflt = true; false))
    unless block_given?   # the Enumerator names only the arguments the caller passed (CRuby)
      given = []
      given << sep unless sep_dflt
      given << limit unless limit_dflt
      return chomp_dflt ? to_enum(:each_line, *given) : to_enum(:each_line, *given, chomp: chomp)
    end
    sep, limit = __line_args(sep, limit)
    if limit == 0
      __check_readable                              # the readability check comes before this one (CRuby prepare_getline_args)
      raise ArgumentError, "invalid limit: 0 for each_line"
    end
    while (l = __getline(sep, limit, chomp))
      yield l
    end
    self
  end
  alias each each_line

  def readlines(sep = $/, limit = nil, chomp: false)
    s, l = __line_args(sep, limit)
    if l == 0
      __check_readable
      raise ArgumentError, "invalid limit: 0 for readlines"
    end
    ls = []
    each_line(s, l, chomp: chomp) { |line| ls << line }
    ls
  end

  def each_char
    return to_enum(:each_char) unless block_given?
    while (c = getc)
      yield c
    end
    self
  end

  def each_byte
    return to_enum(:each_byte) unless block_given?
    while (b = getbyte)
      yield b
    end
    self
  end

  def each_codepoint
    return to_enum(:each_codepoint) unless block_given?
    each_char do |c|
      unless c.valid_encoding?
        raise ArgumentError, "invalid byte sequence in #{c.encoding}"
      end
      yield c.ord
    end
    self
  end

  # ---- encoding --------------------------------------------------------------
  def set_encoding(ext, int = nil, **opts)
    __check_frozen
    ext = Kernel.__string_value(ext) unless nil.equal?(ext) || ext.is_a?(String) || ext.is_a?(Encoding)   # StringValue
    enc = if nil.equal?(ext)
            Encoding.default_external
          else
            (ext.is_a?(Encoding) ? ext : Encoding.find(ext.to_s.split(":", 2)[0]) rescue nil)   # "ext:int": the internal part is ignored
          end
    warn("Unsupported encoding #{ext.to_s.split(':', 2)[0]} ignored", uplevel: 0) if nil.equal?(enc) && !nil.equal?(ext)   # CRuby warns, then keeps the old one
    if enc
      @__enc = enc
      @__buf.force_encoding(enc) unless @__buf.frozen? || @__buf.send(:__chilled?) || !@__writable   # a literal / read-only buffer keeps its own label (CRuby)
    end
    self
  end

  # The BOMs CRuby recognises, longest first so UTF-32LE wins over UTF-16LE.
  BOMS__ = [
    ["\x00\x00\xFE\xFF".b, Encoding::UTF_32BE],
    ["\xFF\xFE\x00\x00".b, Encoding::UTF_32LE],
    ["\xEF\xBB\xBF".b,      Encoding::UTF_8],
    ["\xFE\xFF".b,          Encoding::UTF_16BE],
    ["\xFF\xFE".b,          Encoding::UTF_16LE],
  ].freeze

  def set_encoding_by_bom
    raise FrozenError, "can't modify frozen StringIO: #{inspect}" if frozen?
    head = @__buf.byteslice(0, 4).to_s.b
    BOMS__.each do |bom, enc|
      next unless head.start_with?(bom)
      @__st[0] = bom.bytesize
      @__enc = enc
      @__buf.force_encoding(enc) unless @__buf.frozen?
      return enc
    end
    nil
  end

  def self.open(*args, **opts)
    io = new(*args, **opts)
    return io unless block_given?
    begin
      yield io
    ensure
      io.close
      io.__drop_string            # CRuby drops the buffer when the block ends
    end
  end

  def __drop_string
    @__buf = nil
    nil
  end
end

# CRuby defines StringIO only on `require "stringio"` (`defined?(StringIO)` is nil before).  The class stays a prelude
# one (its #gets sets the caller's $_), kept aside until the require (korb_runtime.c builtin_features) names it.
Kernel.instance_variable_set(:@__korb_stringio, StringIO)
Object.__send__(:remove_const, :StringIO)
module Kernel
  private def __korb_feature_stringio
    Object.const_set(:StringIO, Kernel.instance_variable_get(:@__korb_stringio)) unless Object.const_defined?(:StringIO, false)
    nil
  end
end
