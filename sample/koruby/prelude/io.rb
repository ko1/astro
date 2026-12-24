class IO
  alias_method :initialize_copy, :initialize_copy
  private :initialize_copy

  # The read converter's error (builtins/io.c korb_io_fill_conv_p), with CRuby's econv
  # wording: a conversion between two non-UTF-8 encodings goes by way of UTF-8.
  def self.__rconv_error(code, from, to, bytes, after, cp)
    b = bytes.b
    via = from != "UTF-8" && to != "UTF-8"
    case code
    when 0, 3
      if code == 0                                  # String#encode knows when CRuby names the byte after (a cut character, not a bad lead)
        begin
          (b + after.b).force_encoding(from).encode(to)
        rescue Encoding::InvalidByteSequenceError => e
          raise e
        rescue StandardError
        end
      end
      dst = via ? "UTF-8" : to
      msg = if code == 3 then "incomplete #{b.dump} on #{from}"
            elsif after.empty? then "#{b.dump} on #{from}"
            else "#{b.dump} followed by #{after.b.dump} on #{from}"
            end
      raise Encoding::InvalidByteSequenceError.new(msg).__set_info(from, dst, b, code == 3 ? nil : after.b, code == 3)
    else
      via = false if code == 5                       # a direct converter (EUC-JP <-> Shift_JIS)
      if code == 1 && from == "UTF-8"
        msg = format("U+%04X from UTF-8 to %s", cp, to)
        raise Encoding::UndefinedConversionError.new(msg).__set_info("UTF-8", to, cp.chr(Encoding::UTF_8))
      elsif code == 1 && via
        msg = format("U+%04X to %s in conversion from %s to UTF-8 to %s", cp, to, from, to)
        raise Encoding::UndefinedConversionError.new(msg).__set_info("UTF-8", to, cp.chr(Encoding::UTF_8))
      else
        msg = "#{b.dump} from #{from} to #{via ? "UTF-8" : to}"
        raise Encoding::UndefinedConversionError.new(msg).__set_info(from, via ? "UTF-8" : to, b.dup.force_encoding(from))
      end
    end
  end
  NULL = '/dev/null'    # the platform's null device
  TimeoutError = Class.new(IOError)   # raised by the timeout-bearing IO ops

  # the C closed? itself: an undef'd or redefined #closed? on the object does not change these (CRuby reads the fd)
  CLOSED_P__ = instance_method(:closed?)
  private_constant :CLOSED_P__
  private :__io_uninit?
  private :__io_tied_writer?
  private :__copy_flush, :__copy_buffered, :__copy_write

  # CRuby: "#<File:/path>", "#<IO:fd 3>", "#<IO:<STDOUT>>", " (closed)" suffix.
  def inspect
    return Kernel.instance_method(:to_s).bind_call(self) if __io_uninit?   # IO.allocate: rb_any_to_s
    shut = CLOSED_P__.bind_call(self)
    name = if defined?(@__io_std_name) && @__io_std_name
             "<#{@__io_std_name}>"
           elsif defined?(@__io_path) && @__io_path
             @__io_path
           elsif shut
             nil            # a closed fd-only IO has no name left to print
           else
             "fd #{fileno}"
           end
    s = "#<#{self.class}:#{name}#{shut ? "#{name ? ' ' : ''}(closed)" : ''}>"
    s.ascii_only? ? s.b : s   # CRuby: BINARY while ASCII
  end

  # External/internal encodings.  koruby reads produce UTF-8 (ASCII-8BIT in
  # binary mode); these record what was requested so the accessors round-trip
  # and #set_encoding is not a hard error.
  #
  # The pair is modelled exactly as CRuby's rb_io_ext_int_to_encs: @__enc is the
  # stream's encoding and @__enc2 the external one when a transcoding pair was
  # requested.  A nil @__enc means "follow Encoding.default_external", which is
  # what makes an unqualified read stream track later changes to the default.
  # An encoding argument: Encoding / nil pass through, "-" means "not given",
  # anything else converts with #to_str (CRuby).
  private def __enc_arg(v)
    return nil if v.nil?
    return v if v.is_a?(Encoding)
    v = Kernel.__string_value(v) unless v.is_a?(String)   # StringValue: no #to_str "no implicit conversion", a nil / non-String answer "can't convert"
    # "bom|utf-8" — the BOM prefix only asks that a BOM be honoured on read
    v = v[4..-1] if v.is_a?(String) && v.downcase.start_with?("bom|")
    v == "-" ? nil : v
  end

  # The encoding a read result carries (the C read paths ask once and memoize).
  # a writable stream with no encoding of its own reads in the default external as it is now (CRuby's
  # io_read_encoding; msgpack's spec sets it to BINARY and reads back a Tempfile)
  def __io_read_enc_name
    (internal_encoding || external_encoding || Encoding.default_external).name
  end
  private :__io_read_enc_name
  # The encoding the raw bytes on the stream are in (#getc sizes a character by
  # it).  Always the external one, whether or not a transcoding pair is set.
  def __io_byte_enc_name
    __resolve_enc
    (@__enc2 || @__enc || Encoding.default_external).name
  end
  private :__io_byte_enc_name
  # When an ext→int pair is set, the bytes arrive in the EXTERNAL encoding and
  # the C read path converts them to the tagged (internal) one.  nil = no pair.
  # The read converter's invalid: / undef: / replace: (builtins/io.c korb_io_rconv_setup) as
  # [flags, the replacement in the internal encoding]; nil leaves xml: / fallback: to String#encode.
  def __io_rconv_opts(to_name)
    o = @__ecopts
    return [0, "".b] if o.nil?
    return nil if o[:xml] || o[:fallback]
    flags = 0
    flags |= 1 if o[:invalid] == :replace
    flags |= 2 if o[:undef] == :replace
    repl = o[:replace]
    if repl.nil?                                   # get_replacement_character: U+FFFD for UTF-8 / 16 / 32, else "?"
      repl = flags == 0 ? "".b : __transcode(to_name.match?(/\A(?:UTF-(?:8|16|32)|CESU-8)/) ? "\uFFFD" : "?", "UTF-8", to_name, 0, "")
    else
      repl = repl.to_str unless repl.is_a?(String)
      if repl.encoding.name.casecmp(to_name) != 0
        repl = __transcode(repl, repl.encoding.name, to_name, 0, "")
        return nil unless repl.is_a?(String)
      end
    end
    return nil if repl.bytesize > 32
    [flags, repl.b]
  end
  private :__io_rconv_opts
  def __io_read_xenc_name
    __resolve_enc
    return nil unless @__enc2
    n = @__enc2.name
    __transcodable?(n) ? n : nil
  end
  private :__io_read_xenc_name

  def external_encoding
    raise IOError, "uninitialized stream" if __io_uninit?
    __resolve_enc
    return @__enc2 if @__enc2
    return @__enc if __io_writable?          # a write stream reports nothing when unset
    @__enc || Encoding.default_external
  end

  def internal_encoding
    raise IOError, "uninitialized stream" if __io_uninit?
    __resolve_enc
    return nil unless @__enc2
    @__enc || Encoding.default_external
  end

  # ext/int as requested (nil = not given) and the defaults in effect →
  # the (@__enc, @__enc2) pair.  CRuby's rb_io_ext_int_to_encs, verbatim.
  private def __enc_pair(ext, intern, dext, dint, bom = false)
    default_ext = ext.nil?
    ext = dext if ext.nil?
    if ext == Encoding::BINARY
      intern = nil                            # ASCII-8BIT external: no transcoding
    elsif intern.nil?
      intern = dint
    end
    if intern.nil? || (!bom && intern == ext)
      @__enc = (default_ext && intern != ext) ? nil : ext
      @__enc2 = nil
    else
      @__enc = intern
      @__enc2 = ext
    end
    __io_enc_reset          # the C read/write paths memoize the resolved encoding
  end

  # A mode string may carry "…:external[:internal]"; the encodings are resolved
  # once, on first use, against the defaults as they were when the stream opened.
  private def __resolve_enc
    return if @__enc_done
    @__enc_done = true
    ext = nil
    int = nil
    intnone = false
    spec = @__io_modestr
    if spec && (i = spec.index(":"))
      e, n = spec[(i + 1)..-1].split(":", 2)
      # "r:bom|utf-8": the BOM prefix only asks that a leading BOM be honoured
      bom = e.is_a?(String) && e.downcase.start_with?("bom|")
      e = e[4..-1] if bom
      bom = false if bom && !e.downcase.start_with?("utf-")   # a BOM is only looked for with a UTF encoding
      ext = Encoding.__find_or_nil(e) if e && !e.empty? && e != "-"   # an unknown name was warned about at open
      int = Encoding.__find_or_nil(n) if n && !n.empty? && n != "-"
      intnone = n == "-"                          # "ext:-": no internal encoding, not Encoding.default_internal
      if bom && (name = __io_bom_encoding)
        ext = Encoding.find(name)                 # the BOM wins over the named encoding (CRuby)
      end
    end
    ext = Encoding::BINARY if ext.nil? && __io_binmode_raw?
    # the defaults as they were when the stream was created (captured in C)
    __enc_pair(ext, int, @__ext_enc0 || Encoding.default_external, intnone ? nil : @__int_enc0)
  end

  # CRuby's validate_enc_binmode for a stream with no external encoding of its own:
  # Encoding.default_external stands in, so an ASCII-incompatible one needs binmode.
  # Called from the C open paths only when default_external is ASCII-incompatible.
  private def __check_defext_binmode
    __resolve_enc
    return if @__enc2 || __io_binmode_raw? || !__io_readable?
    return if (@__enc || @__ext_enc0 || Encoding.default_external).ascii_compatible?
    close
    raise ArgumentError, "ASCII incompatible encoding needs binmode"
  end

  # A leading byte-order mark decides the external encoding (and is consumed).
  # CRuby refuses when the stream is not in binary mode or already carries an
  # encoding of its own.
  def set_encoding_by_bom
    raise ArgumentError, "ASCII incompatible encoding needs binmode" unless __io_binmode_raw?
    __resolve_enc
    raise ArgumentError, "encoding conversion is set" if @__enc2
    if @__enc && @__enc != Encoding::BINARY
      raise ArgumentError, "encoding is set to #{@__enc.name} already"
    end
    name = __io_bom_encoding
    return nil unless name
    set_encoding(name)
    external_encoding
  end

  def set_encoding(*args, **opts)
    if args.empty? || args.length > 2
      raise ArgumentError, "wrong number of arguments (given #{args.length}, expected 1..2)"
    end
    ext, int = args
    raise TypeError, "no implicit conversion of nil into String" if nil.equal?(ext) && !nil.equal?(int)
    # CRuby's name_for_encoding: the NAME itself must be ASCII-compatible, for
    # either argument (an encoding name is read as a C string).
    if (String === ext && !ext.encoding.ascii_compatible?) ||
       (String === int && !int.encoding.ascii_compatible?)
      raise ArgumentError, "invalid encoding name (non ASCII)"
    end
    __check_newline_opt(opts[:newline]) unless opts[:newline].nil?
    __check_newline_binmode(opts)
    __apply_univ_opts(opts)
    __record_ecopts(opts)
    int_obj = args[1]                          # CRuby's warning for the INTERNAL name shows the object as given (#to_s); the external one its #to_str
    ext = __enc_arg(ext)
    # "-" (or a "ext:-" pair) means "explicitly no internal encoding", which is
    # not the same as leaving it out (that one falls back to the default).
    int_none = (args.length >= 2 && String === int && int == "-")
    int = __enc_arg(int)
    if nil.equal?(int) && String === ext && ext.include?(":")
      ext, int = ext.split(":", 2)
      if int == "-" then int = nil; int_none = true end
    end
    ext_obj = args[0]
    two = args.length == 2
    ext_unknown = two && String === ext && Encoding.__find_or_nil(ext).nil?
    # the 2-argument form shows each argument as given (#to_s); the 1-argument form the #to_str name
    ext = __open_enc(ext, (!two || ext_obj.nil? || ext_obj.is_a?(String) || ext_obj.is_a?(Encoding) ? ext : ext_obj))
    int_unknown = two && !int_none && String === int && Encoding.__find_or_nil(int).nil?
    int = __open_enc(int, (int_obj.nil? || int_obj.is_a?(String) || int_obj.is_a?(Encoding) ? int : int_obj))
    # CRuby's validate_enc_binmode: an unset external encoding still means
    # default_external here, so `set_encoding(nil)` is checked too.
    eff = Encoding === ext ? ext : Encoding.default_external
    if !eff.ascii_compatible? && !__io_binmode_raw? && nil.equal?(int) && !__io_writable?
      raise ArgumentError, "ASCII incompatible encoding needs binmode"
    end
    @__enc_done = true          # an explicit set_encoding wins over the mode string
    if ext_unknown && Encoding === int
      @__enc = int                            # CRuby: an unknown external name leaves the internal one as the stream's encoding, no pair
      @__enc2 = nil
      __io_enc_reset
    elsif int_unknown && Encoding === ext && ext != Encoding::BINARY
      # CRuby: an unknown internal name pairs the external with the default external, even when they are the same
      @__enc = Encoding.default_external
      @__enc2 = ext
      __io_enc_reset
    else
      __enc_pair(ext, int, Encoding.default_external, int_none ? nil : Encoding.default_internal)
    end
    @__wconv = @__wxconv = @__wbom = nil
    self
  end

  private :__argf_seek, :__argf_pos_set, :__argf_lineno, :__argf_universal_newline?

  private def __argf_encoding
    [@__enc, @__enc2, @__ecopts, @__nl, __argf_universal_newline?] if @__enc
  end

  private def __argf_apply_encoding(settings)
    @__enc, @__enc2, @__ecopts, @__nl, universal_newline = settings
    @__enc_done = true
    @__wconv = @__wxconv = @__wbom = nil
    __io_set_univ(universal_newline)
    __io_wnl_reset
    __io_enc_reset
  end

  # The encoding a write transcodes INTO (nil = write the bytes as given).  Only
  # an explicitly requested external encoding counts, and only one koruby has a
  # converter for; the C write path asks once and memoizes.
  def __io_write_enc_name
    __resolve_enc
    e = @__enc2 || @__enc
    (e && e != Encoding::BINARY && (__transcodable?(e.name) || e == Encoding::UTF_16 || e == Encoding::UTF_32 || e.dummy?)) ? e.name : nil   # a dummy encoding (UTF-7) has no converter: the write raises ConverterNotFoundError like CRuby
  end
  private :__io_write_enc_name

  # Accepts the option and records it: the C write path reads @__nl to decide
  # whether a written "\n" becomes "\r\n" (:crlf) or "\r" (:cr).
  private def __check_newline_opt(v)
    raise ArgumentError, "newline decorator with binary mode" if __io_binmode_raw? && !@__io_flagsbin
    __check_newline_value(v)
  end

  # The three boolean spellings set the same decorator as :newline, so binary
  # mode rejects them too (CRuby: rb_econv_prepare_options + validate_enc_binmode).
  private def __check_newline_binmode(opts)
    return unless __io_binmode_raw?
    return if @__io_flagsbin
    if opts[:universal_newline] || opts[:crlf_newline] || opts[:cr_newline]
      raise ArgumentError, "newline decorator with binary mode"
    end
  end

  # the transcoding write path with the open options' invalid:/undef:/replace: (and
  # String#encode's exceptions when a conversion fails)
  private def __wencode(str, enc)
    en = enc.to_s                                                # a name String (from the C write path) or an Encoding
    if en.casecmp?("UTF-16") || en.casecmp?("UTF-32")          # the dummy encodings: a BOM first, then big-endian
      be = en.casecmp?("UTF-16") ? Encoding::UTF_16BE : Encoding::UTF_32BE
      out = (@__ecopts ? str.encode(be, **@__ecopts) : str.encode(be)).b
      unless @__wbom
        @__wbom = true
        out = (en.casecmp?("UTF-16") ? "\xFE\xFF" : "\x00\x00\xFE\xFF").b + out
      end
      return out
    end
    if (ac = Encoding::Converter.asciicompat_encoding(enc))
      # Keep shifts and partial input across writes so close can finish the conversion.
      opts = @__ecopts || {}
      @__wconv ||= Encoding::Converter.new(ac, en, **opts)
      s = str.encode(ac, **opts)
      return @__wconv.convert(s) if @__wconv
    end
    @__ecopts ? str.encode(enc, **@__ecopts) : str.encode(enc)
  end
  private def __wfinish
    w = @__wconv
    x = @__wxconv
    @__wconv = @__wxconv = nil
    return w ? w.finish : nil unless x
    w.convert(x.finish) + w.finish                 # the decorator's tail (the closing quote) through the second stage
  end

  # the read side of the same: the bytes came in `from`, the result is the internal encoding
  private def __rencode(str, from)
    str.force_encoding(from).encode(internal_encoding || Encoding.default_internal || from, **(@__ecopts || {}))
  end

  private def __record_ecopts(opts)
    ec = opts.slice(:invalid, :undef, :replace, :fallback, :xml).compact
    @__ecopts = ec unless ec.empty?
    __io_set_xml(true) if ec[:xml]
  end

  # xml: — one converter with the decorator for the whole stream (:attr opens the quote on the first write,
  # #close closes it through __wfinish), to the external encoding when there is one
  private def __wxml(str)
    unless @__wconv
      __resolve_enc
      e = @__enc2 || @__enc
      src = str.ascii_only? || str.encoding == Encoding::BINARY ? Encoding::UTF_8 : str.encoding
      ac = e && Encoding::Converter.asciicompat_encoding(e)
      if ac && ac.name.start_with?("stateless-")   # a stateful target: decorate on the way to its stateless twin (CRuby)
        @__wxconv = Encoding::Converter.new(src, ac, xml: @__ecopts[:xml])
        @__wconv = Encoding::Converter.__open(ac.name, e.to_s, 0, Encoding::Converter.allocate)
      else
        @__wconv = e && e != Encoding::BINARY && e != src ? Encoding::Converter.new(src, e, xml: @__ecopts[:xml])
                                                          : Encoding::Converter.new("", "", xml: @__ecopts[:xml])   # the decorator alone
      end
    end
    first = @__wxconv || @__wconv
    se = first.source_encoding
    s = first.convert(se && !str.ascii_only? && str.encoding != se ? str.encode(se) : str)
    @__wxconv ? @__wconv.convert(s) : s
  end

  # universal newline on read: an explicit newline: wins, then the *_newline: flags, then textmode:
  private def __apply_univ_opts(opts)
    if !opts[:newline].nil?
      __io_set_univ(opts[:newline] == :universal)
    elsif %i[universal_newline crlf_newline cr_newline lf_newline].any? { |k| !opts[k].nil? }
      __io_set_univ(opts[:universal_newline] ? true : false)
    elsif opts[:textmode]
      __io_set_univ(true)
    end
  end

  private def __check_newline_value(v)
    unless %i[lf crlf cr universal].include?(v)
      raise ArgumentError, "unexpected value for newline option: #{v}" if v.is_a?(Symbol)
      raise ArgumentError, "unexpected value for newline option"
    end
    @__nl = v
    __io_wnl_reset
  end


  # rb_warn from a method written in Ruby: positioned at the first caller outside <internal:, handed to Warning.warn alone
  private def __rb_warn_at_caller(msg)
    return nil if $VERBOSE.nil?
    locs = (::Kernel.caller_locations(1) || []).reject { |l| l.path.start_with?("<internal:") }
    loc = locs[0]
    ::Warning.warn("#{loc ? "#{loc.path}:#{loc.lineno}: " : ""}warning: #{msg}\n")
    nil
  end
  private def __enc_opt(v)
    if !v.nil? && !v.is_a?(Encoding) && !v.is_a?(String)   # rb_to_encoding: #to_str only, never #to_s
      raise TypeError, "no implicit conversion of #{v == true || v == false ? v : v.class} into String" unless v.respond_to?(:to_str)
      s = v.to_str
      raise TypeError, "can't convert #{Kernel.__cname(v)} into String (#{Kernel.__cname(v)}#to_str gives #{Kernel.__cname(s)})" unless s.is_a?(String)
      v = s
    end
    if v.is_a?(String) && v.downcase.start_with?("bom|")   # BOM は読み取り時の話
      v = v[4..-1]
      if v.downcase.start_with?("utf-")
        @__bom_req = true
      else
        __rb_warn_at_caller("BOM with non-UTF encoding #{v} is nonsense")   # parse_mode_enc (rb_warn: Warning.warn(msg), no category)
      end
    end
    v == "-" ? nil : v      # "-" は「指定なし」を意味する (CRuby)
  end

  # "bom|utf-8": consume a leading BOM if there is one and let it name the
  # external encoding; with no BOM the named encoding stands (CRuby).
  private def __apply_bom_opt   # called from the C open path too (C dispatch ignores visibility)
    @__bom_req = nil
    name = __io_bom_encoding
    set_encoding(name) if name
  end

  # The open path only WARNS about an encoding nobody knows and carries on;
  # String#force_encoding is the strict one (CRuby rb_io_extract_modeenc).
  private def __open_enc(v, shown = v)
    return v unless v.is_a?(String)
    raise ArgumentError, "invalid encoding name (NUL byte)" if v.include?("\0")   # read as a C string
    begin
      Encoding.find(v)
    rescue ArgumentError
      warn("Unsupported encoding #{shown} ignored", uplevel: 0)   # prelude frames do not count
      nil
    end
  end

  private def __apply_extracted_open_opts(ext, int, intnone, bom, ecflags, opts, descriptor)
    if descriptor && opts && false.equal?(opts[:autoclose])
      @autoclose = false
      __keep_fd(true)
    end
    @__enc_done = true
    __enc_pair(ext && Encoding.find(ext), int && Encoding.find(int),
               @__ext_enc0, intnone ? nil : @__int_enc0, bom)
    if bom
      if (name = __io_bom_encoding)
        __enc_pair(Encoding.find(name), @__enc2 && @__enc, @__ext_enc0, @__int_enc0)
        if !@__enc2 && !@__enc.ascii_compatible? && !__io_binmode_raw?
          raise ArgumentError, "ASCII incompatible encoding needs binmode"
        end
      else
        @__enc2 = nil
        __io_enc_reset
      end
    end
    __record_ecopts(opts) if opts
    converter = Encoding::Converter
    @__nl = if (ecflags & converter::CRLF_NEWLINE_DECORATOR) != 0 then :crlf
            elsif (ecflags & converter::CR_NEWLINE_DECORATOR) != 0 then :cr
            elsif (ecflags & converter::LF_NEWLINE_DECORATOR) != 0 then :lf
            end
    self
  end

  private def __apply_open_opts(opts, path_open = false)
    return self unless opts.is_a?(Hash) && !opts.empty?
    if opts.key?(:autoclose) && !path_open   # a path open makes its own fd: CRuby ignores autoclose: there (File.open(fd) honors it)
      @autoclose = opts[:autoclose] ? true : false
      __keep_fd(!@autoclose)
    end
    # the newline decorator is rejected against the mode the stream was OPENED
    # with, before :binmode below can turn a text stream binary
    __check_newline_opt(opts[:newline]) unless opts[:newline].nil?   # nil = not given (CRuby)
    __check_newline_binmode(opts)
    if opts[:newline].nil?                     # the boolean spellings of the write decorator
      nl = (:crlf if opts[:crlf_newline]) || (:cr if opts[:cr_newline]) || (:lf if opts[:lf_newline])
      __check_newline_value(nl) if nl
    end
    if (!opts[:encoding].nil? || !opts[:external_encoding].nil? || !opts[:internal_encoding].nil?) && @__io_modestr.to_s.include?(":")
      close
      raise ArgumentError, "encoding specified twice"   # "r:utf-8" plus encoding: (CRuby)
    end
    __apply_univ_opts(opts)
    __record_ecopts(opts)
    __binmode_flag if opts[:binmode]   # the option only flips byte semantics; an explicit encoding: still wins
    ext = __enc_opt(opts[:external_encoding])
    int = __enc_opt(opts[:internal_encoding])
    enc = __enc_opt(opts[:encoding])
    if enc && (ext || int)
      # CRuby: 明示的な external/internal が :encoding に勝ち、警告を出す
      warn("Ignoring encoding parameter '#{enc}': #{ext ? 'external' : 'internal'}_encoding is used",
           uplevel: 0)
      enc = nil
    end
    if enc
      if enc.is_a?(String) && enc.include?(":")
        ext, int = enc.split(":", 2)
      else
        ext = enc
      end
    end
    if ext || int
      # the open path is CRuby's rb_io_ext_int_to_encs directly: an internal
      # encoding alone still leaves the external one "not given"
      @__enc_done = true
      __enc_pair(__open_enc(ext), __open_enc(int),
                 Encoding.default_external, Encoding.default_internal)
      # CRuby's validate_enc_binmode: a readable text stream cannot read an ASCII-incompatible encoding
      e = @__enc
      if path_open != :pipe && e && !e.ascii_compatible? && !@__enc2 && !__io_binmode_raw? && __io_readable?
        close
        raise ArgumentError, "ASCII incompatible encoding needs binmode"
      end
    end
    __apply_bom_opt if @__bom_req
    self
  end
end

class IO
  # IO.select: an element that is not an IO must answer #to_io with one; the
  # result names the objects as given.
  class << self
    alias_method :__select_raw, :select
    private :__select_raw
    def select(reads, writes = nil, excepts = nil, timeout = nil)
      unless timeout.nil? || timeout.is_a?(Numeric)   # rb_time_interval reads the timeout before any set
        raise TypeError, "can't convert #{Kernel.__cname(timeout)} into time interval" unless timeout.respond_to?(:divmod, true)
      end
      sets = [reads, writes, excepts].map { |set|
        next nil if set.nil?
        raise TypeError, "wrong argument type #{set.class} (expected Array)" unless set.is_a?(Array)
        set.map { |o|
          next [o, o] if o.is_a?(IO)
          raise TypeError, "no implicit conversion of #{Kernel.__cname(o)} into IO" unless o.respond_to?(:to_io, true)
          io = o.__send__(:to_io)
          raise TypeError, "can't convert #{Kernel.__cname(o)} into IO (#{Kernel.__cname(o)}#to_io gives #{Kernel.__cname(io)})" unless io.is_a?(IO)
          [o, io]
        }
      }
      r = __select_raw(*sets.map { |set| set&.map(&:last) }, timeout)
      return r if r.nil?
      r.each_with_index.map { |ready, i|
        ready.map { |io|
          o = sets[i].find { |pair| pair[1].equal?(io) }[0]
          o.__send__(:to_io) if !o.is_a?(IO) && o.respond_to?(:to_io, true)   # CRuby asks a ready element again (rb_io_get_io)
          o
        }
      }
    end
  end

  # An each_char Enumerator has no size; a closed stream raises when iterated.
  # One getc at a time: a break must leave the rest of the stream unread (CRuby).
  alias_method :__each_char_raw, :each_char
  private :__each_char_raw
  def each_char(&blk)
    return to_enum(:each_char) { nil } unless blk
    raise IOError, "closed stream" if closed?
    return __each_char_raw(&blk) if internal_encoding   # transcoding: getc does not apply invalid:/undef: yet (todo)
    while (ch = getc)
      blk.call(ch)
    end
    self
  end
end

# FileTest — the File predicates as module functions.
module FileTest
  %i[exist? exists? file? directory? readable? writable? executable? size size?
     zero? symlink? blockdev? chardev? pipe? socket? setgid? setuid? sticky?
     owned? grpowned? world_readable? world_writable? identical? empty?].each do |m|
    next unless File.respond_to?(m)
    define_method(m) { |*a| File.__send__(m, *a) }
    module_function m
  end
end

# Kernel#open — File.open, or IO.popen when the name starts with "|".
module Kernel
  def open(name, *rest, **opts, &blk)
    if name.respond_to?(:to_open)
      io = name.to_open(*rest, **opts)
      return io unless blk
      begin
        return blk.call(io)
      ensure
        io.close if io.respond_to?(:close) && !io.closed?
      end
    end
    # Ruby 4: a leading '|' is a file name, not a command.  File.new, not File.open: CRuby opens it in C
    # (rb_io_s_open), so a stubbed File.open is not reached.
    io = File.new(File.path(name), *rest, **opts)
    return io unless blk
    begin
      blk.call(io)
    ensure
      io.close unless io.closed?
    end
  end
  module_function :open
end

# IO::WaitReadable / IO::WaitWritable and the Errno::EAGAIN subclasses the
# *_nonblock methods raise, so `rescue IO::WaitReadable` works.
class IO
  # IO#timeout (Ruby 3.2): the wait limit for operations that consult it.
  def timeout = @__io_timeout
  def timeout=(v)
    unless v.nil?
      raise TypeError, "can't convert #{v == true || v == false ? v.inspect : v.class} into time interval" unless v.is_a?(Numeric) && !v.is_a?(Complex)
      if v.is_a?(Float)   # rb_time_interval: negative first, then the Time range
        raise ArgumentError, "time interval must not be negative" if v < 0
        raise RangeError, "#{format('%f', v)} out of Time range" if v.nan? || v.infinite? || v >= 9223372036854775808.0
      else                # the whole seconds must fit a long (NUM2TIMET), before the sign
        i = v.is_a?(Rational) ? v.floor : v
        raise RangeError, "bignum too big to convert into 'long'" if i.is_a?(Integer) && (i >= 9223372036854775808 || i < -9223372036854775808)
        raise ArgumentError, "time interval must not be negative" if v < 0
      end
    end
    __io_timeout_set(v)   # what a blocking wait on this stream gives up after
    @__io_timeout = v
  end
  private :__io_timeout_set
end

class IO
  module WaitReadable; end
  module WaitWritable; end
  class EAGAINWaitReadable < Errno::EAGAIN; include WaitReadable; end
  class EAGAINWaitWritable < Errno::EAGAIN; include WaitWritable; end
  EWOULDBLOCKWaitReadable = EAGAINWaitReadable          # same errno on Linux
  EWOULDBLOCKWaitWritable = EAGAINWaitWritable
  class EINPROGRESSWaitReadable < Errno::EINPROGRESS; include WaitReadable; end
  class EINPROGRESSWaitWritable < Errno::EINPROGRESS; include WaitWritable; end
end

class IO
  # Byte/codepoint iteration on top of the C getbyte/getc primitives.
  def each_byte(&blk)
    return to_enum(:each_byte) unless blk
    while (b = getbyte)
      blk.call(b)
    end
    self
  end

  def each_codepoint(&blk)
    return to_enum(:each_codepoint) unless blk
    each_char do |ch|
      blk.call(ch.ord)
      raise IOError, "closed stream" if closed?   # the block closed it: the next read would be on a closed stream (CRuby)
    end
    self
  end

  def readbyte
    b = getbyte
    raise EOFError, "end of file reached" if b.nil?
    b
  end

  # putc writes a character: a String's first character, or an Integer chr.
  # String なら先頭 1 文字、それ以外は #to_int したバイト値を書く。
  # 空文字列は何も書かない。戻り値は常に引数そのもの。
  def putc(obj) = __putc_write(obj)

  def to_io = self

  # koruby always closes the descriptor with the IO; record the preference.
  def autoclose?
    raise IOError, "closed stream" if CLOSED_P__.bind_call(self)
    @autoclose.nil? ? true : @autoclose
  end
  def autoclose=(v)
    raise IOError, "closed stream" if CLOSED_P__.bind_call(self)
    @autoclose = v ? true : false
    __keep_fd(!@autoclose)
    v
  end

  def self.try_convert(obj)
    return obj if IO === obj
    # a BasicObject has no #is_a?/#respond_to? of its own — reach them through Object
    return nil unless ::Object.instance_method(:respond_to?).bind_call(obj, :to_io)
    io = obj.to_io
    raise TypeError, "can't convert #{Kernel.__cname(obj)} into IO (#{Kernel.__cname(obj)}#to_io gives #{Kernel.__cname(io)})" unless io.is_a?(IO)
    io
  end

  # IO.copy_stream(src, dst[, copy_length[, src_offset]]) — src/dst は path
  # (String/#to_path) でも IO 風オブジェクト (#read / #write) でもよい。path を
  # 渡した側だけこちらで open/close する。src_offset 指定時は src の現在位置を
  # 動かさない (CRuby は pread 相当)。戻り値はコピーしたバイト数。
  def self.copy_stream(src, dst, copy_length = nil, src_offset = nil)
    copy_length = __cs_int(copy_length)
    src_offset = __cs_int(src_offset)
    copy_length = nil if copy_length && copy_length < 0    # 負の length は「全部」
    src_io, src_opened = __cs_io(src, "rb")
    begin
      src_native = src_io.is_a?(IO)
      if src_native
        raise IOError, "closed stream" if src_io.closed?
        raise IOError, "not opened for reading" unless IO.instance_method(:__io_readable?).bind_call(src_io)
      end
      dst_io, dst_opened = __cs_io(dst, "wb")
      begin
        saved = nil
        if src_offset && !src_native
          raise ArgumentError, "cannot specify src_offset for non-IO"
        end
        if src_offset
          saved = src_io.pos
          src_io.seek(src_offset)
        end
        copied = 0
        chunk = 65536
        dst_native = dst_io.is_a?(IO)
        if dst_native
          if src_native && !src_offset
            buffered = IO.instance_method(:__copy_buffered).bind_call(src_io)
            buffered = [buffered, copy_length].min if copy_length
            if buffered > 0
              # Unread the destination before draining the source's buffer.
              IO.instance_method(:__copy_flush).bind_call(dst_io, true)
              data = src_io.readpartial(buffered, "".b)
              dst_io.write(data)
              copied = data.bytesize
            end
          end
          IO.instance_method(:__copy_flush).bind_call(dst_io)
        end
        # 読めた分だけ即座に書く (#read(n) は n バイト揃うまで待つので、pipe
        # 越しの対話 — 相手が返事を待っている — でデッドロックする)。
        partial = src_io.respond_to?(:readpartial)
        loop do
          want = copy_length ? copy_length - copied : chunk
          want = chunk if want > chunk
          break if want <= 0
          data = nil
          if partial
            begin
              data = src_io.readpartial(want, "".b)  # CRuby passes a buffer: (size, buf), ASCII-8BIT
            rescue EOFError
              break
            rescue SystemCallError => e
              raise unless src_native
              raise SystemCallError.new(src_offset ? "pread" : "read", e.errno)
            end
          else
            data = src_io.read(want, "".b)
          end
          break if data.nil? || data.empty?
          if src_native && dst_native
            begin
              IO.instance_method(:__copy_write).bind_call(dst_io, data)
            rescue Errno::EPIPE
              # Linux's sendfile reports EPIPE on a regular file to a pipe or socket.
              if RUBY_PLATFORM.include?("linux") && src_io.stat.file? && (dst_io.stat.pipe? || dst_io.stat.socket?)
                raise Errno::EPIPE, "sendfile"
              end
              raise
            end
          else
            dst_io.write(data)
            dst_io.flush if dst_io.respond_to?(:flush)
          end
          copied += data.bytesize
        end
        dst_io.flush if !dst_native && dst_io.respond_to?(:flush)
        copied
      ensure
        begin
          src_io.seek(saved) if saved
        ensure
          dst_io.close if dst_opened
        end
      end
    ensure
      src_io.close if src_opened
    end
  end

  # copy_stream の length / offset: nil はそのまま、他は #to_int (CRuby)。
  def self.__cs_int(v)
    return v if v.nil? || v.is_a?(Integer)
    unless v.respond_to?(:to_int)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into Integer"
    end
    n = v.to_int
    unless n.is_a?(Integer)
      raise TypeError, "can't convert #{Kernel.__cname(v)} into Integer (#{Kernel.__cname(v)}#to_int gives #{Kernel.__cname(n)})"
    end
    n
  end
  private_class_method :__cs_int

  # → [io, opened_here?].  path (String / #to_path) のときだけ open する。
  def self.__cs_io(obj, mode)
    # an IO as is; a String or #to_path (Pathname has #read too) is a path; else duck-typed (CRuby)
    return [obj, false] if obj.is_a?(IO) || obj.equal?(ARGF)
    if !obj.is_a?(String) && obj.respond_to?(:to_path) && (io = IO.try_convert(obj))
      return [io, false]                       # rb_io_check_io first: a Tempfile is its File
    end
    if !obj.is_a?(String) && !obj.respond_to?(:to_path) &&
       (mode == "rb" ? (obj.respond_to?(:readpartial) || obj.respond_to?(:read)) : obj.respond_to?(:write))
      return [obj, false]
    end
    # rb_check_string_type answering nil: not a path, so an IO-like (its #read / #write is missing later: NoMethodError)
    return [obj, false] if !obj.is_a?(String) && !obj.respond_to?(:to_path) && obj.respond_to?(:to_str) && String.try_convert(obj).nil?
    path = obj
    unless path.is_a?(String)
      path = obj.to_path if obj.respond_to?(:to_path)
      path = String.try_convert(path) || path unless path.is_a?(String)
      # a #to_path that does not give a String is a TypeError, not an fd
      raise TypeError, "no implicit conversion of #{Kernel.__cname(path)} into String" unless path.is_a?(String)
    end
    [File.open(path, mode), true]
  end
  private_class_method :__cs_io
end

module Kernel
  # Kernel#putc — $stdout.putc の private ショートカット (CRuby と同じく
  # Kernel の private instance method)。
  private def putc(obj)
    out = $stdout
    out.equal?(self) ? __putc_write(obj) : out.__send__(:putc, obj)   # rb_f_putc: forward() calls even a private #putc
  end

  # rb_io_putc: writes through #write, so a write-only $stdout works
  private def __putc_write(obj)
    if obj.is_a?(String)
      c = obj[0]
      write(c) if c
    elsif obj.nil?
      raise TypeError, "no implicit conversion of nil into Integer"
    elsif obj.is_a?(Numeric) || obj.respond_to?(:to_int, true)
      if obj.is_a?(Float) && (!obj.finite? || obj >= 2**63 || obj < -(2**63))   # NUM2LONG
        raise RangeError, "float #{format('%-.10g', obj)} out of range of integer"
      end
      n = obj.is_a?(Numeric) ? obj.to_int : obj.__send__(:to_int)   # rb_to_int ignores visibility
      raise RangeError, "bignum too big to convert into 'long'" if n.is_a?(Integer) && (n >= 2**63 || n < -(2**63))
      write((n & 0xff).chr)
    else
      raise TypeError, "no implicit conversion of #{obj.equal?(true) || obj.equal?(false) ? obj.inspect : obj.class} into Integer"
    end
    obj
  end

  # -n/-p's $_-editing helpers (CRuby ruby.c), defined by main.c's wrapper.  Here, not in that
  # wrapper: the prelude's $_ is the caller's, like the C methods these stand for.
  def self.__dash_n_helpers
    __dash_n_define                      # C methods (korb_m_k_dn_*): the String method's $~ is the caller's, as CRuby's
    module_function :chomp, :chop, :sub, :gsub
  end
  private_class_method :__dash_n_helpers
end

class IO
  # The C #binmode flips the byte-semantics flag; CRuby additionally pins the
  # encodings (external BINARY, no internal), which is what #external_encoding
  # reports afterwards.
  alias __binmode_flag binmode
  private :__binmode_flag
  def binmode
    __binmode_flag
    @__enc_done = true
    @__enc = Encoding::BINARY
    @__enc2 = nil
    @__wconv = @__wxconv = @__wbom = nil
    __io_enc_reset
    self
  end
end
