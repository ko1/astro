# frozen_string_literal: true
#
# strscan.rb — a pure-Ruby StringScanner for koruby (koruby ships no C
# strscan extension).  Covers the common surface: scan / skip / check / match? /
# scan_until / skip_until / getch / peek / pos / eos? / rest / terminate / reset
# and capture access via [].  Matching is anchored at the current position
# (StringScanner semantics), realised through Regexp#match on the remaining
# substring with an empty pre_match.
class StringScanner
  Version = "3.1.9.dev"
  class Error < StandardError; end

  attr_reader :string

  # An allocate-d (never initialized) scanner holds this in @string / @pos / @md instead of nil: any use of them raises
  # (CRuby: "uninitialized StringScanner object") with no check on the scan paths.  #pos / #string just return it.
  class UninitValue < BasicObject
    def method_missing(*) = ::Kernel.raise(::ArgumentError, "uninitialized StringScanner object")
    def respond_to_missing?(*) = true
  end
  UNINIT = UninitValue.new

  def self.allocate
    o = super
    o.__send__(:__uninit_set)
    o
  end
  def __uninit_set
    @string = UNINIT
    @pos = UNINIT
    @cpos = nil
    @prev = 0
    @md = UNINIT
    @fixed_anchor = false
  end
  private :__uninit_set

  # What dup copies of a match: strscan.c copies the registers (offsets) but not the regexp, so the group names are gone.
  class Regs
    def initialize(md, pre)
      @a = md.to_a
      @pre = pre
      @post = md.post_match
    end
    def [](i)
      raise IndexError, "undefined group name reference: #{i}" unless i.is_a?(Integer)
      @a[i]
    end
    def size = @a.size
    def captures = @a[1..]
    def named_captures = {}
    def pre_match = @pre
    def post_match = @post
    def is_a?(c) = c == Regs || c == Object || c == Kernel || c == BasicObject
  end

  # The match of a String pattern compared by bytes (strscan.c memcmp / rb_memsearch): offsets into the subject, no Regexp.
  class SMatch
    def initialize(str, beg, len)
      @str = str; @beg = beg; @len = len
    end
    def [](i)
      raise IndexError, "undefined group name reference: #{i}" unless i.is_a?(Integer)
      i == 0 ? @str.byteslice(@beg, @len) : nil
    end
    def size = 1
    def to_a = [self[0]]
    def captures = []
    def names = []
    def named_captures = {}
    def pre_match = @str.byteslice(0, @beg)
    def post_match = @str.byteslice(@beg + @len..)
    def byteoffset(i) = i == 0 ? [@beg, @beg + @len] : [nil, nil]
    def is_a?(c) = c == SMatch || c == Object || c == Kernel || c == BasicObject
  end

  def initialize_copy(orig)
    return self if equal?(orig)
    raise TypeError, "wrong argument type #{Kernel.__cname(orig)} (expected StringScanner)" unless StringScanner === orig
    @string = orig.instance_variable_get(:@string)
    @pos = orig.instance_variable_get(:@pos)
    @cpos = orig.instance_variable_get(:@cpos)
    @prev = orig.instance_variable_get(:@prev)
    @fixed_anchor = orig.instance_variable_get(:@fixed_anchor)
    @md_base = orig.instance_variable_get(:@md_base)
    @venc_size = nil
    md = orig.instance_variable_get(:@md)
    if MatchData === md && !md.names.empty?
      md = Regs.new(md, orig.pre_match)
      @md_base = 0
    end
    @md = md
    self
  end

  # integer_at(specifier, base = 10): self[specifier] parsed like rb_int_parse_cstr (nil when there are no digits)
  def integer_at(specifier, base = 10)
    base = Kernel.__to_int(base)
    str = self[specifier] or return nil
    return nil if str.empty?
    v = str.to_i(base)
    v == 0 && !str.match?(/\A\s*[+-]?0/) ? nil : v
  end

  # CRuby's scan pointer counts BYTES, so @pos is a byte offset.  Matching needs
  # a character offset, so @cpos mirrors it and is recomputed lazily (nil) after
  # an operation that can land mid-character.
  def initialize(string, _dup = false, fixed_anchor: false)
    unless String === string
      raise TypeError, "no implicit conversion of #{string.nil? || string == true || string == false ? string.inspect : string.class} into String" unless string.respond_to?(:to_str)
      string = string.to_str
    end
    @string = string
    @pos = 0
    @cpos = 0
    @prev = 0
    @md = nil
    @fixed_anchor = fixed_anchor ? true : false
  end

  # CRuby keeps the scan state in a C struct, so a frozen scanner still scans; here the state is ivars,
  # so freezing only sets the flag the user sees (#frozen? is true) and the ivars stay writable.
  def freeze; @__frozen = true; self; end
  def frozen? = @__frozen == true

  def self.must_C_version; self; end

  def fixed_anchor? = @fixed_anchor

  def string=(s)
    unless String === s
      raise TypeError, "no implicit conversion of #{Kernel.__cname(s)} into String" unless s.respond_to?(:to_str)
      s = s.to_str
    end
    @string = s
    @venc_size = nil
    @pos = 0
    @cpos = 0
    @prev = 0
    @md = nil
    s
  end

  def __cpos
    @cpos ||= @string.byteslice(0, @pos).to_s.length
  end
  private :__cpos

  def pos; @pos; end
  def __pos_set_rb(n)   # EXPERIMENT SSMSZ: #pos= / #pointer= are C (Class#__ss_install); this takes what C does not
    n = n.to_int if !n.is_a?(Integer) && n.respond_to?(:to_int)
    raise TypeError, "no implicit conversion into Integer" unless n.is_a?(Integer)
    n += @string.bytesize if n < 0
    raise RangeError, "index out of range" if n < 0 || n > @string.bytesize
    @cpos = nil
    @pos = n
  end
  alias_method :pointer, :pos

  def eos?; @pos >= @string.bytesize; end
  def rest; @string.byteslice(@pos, @string.bytesize - @pos) || ""; end
  def rest_size; @string.bytesize - @pos; end
  # reset / terminate / string= / << forget the cached validity: the subject may
  # have been mutated in between (same length included)
  def reset; @string.bytesize; @pos = 0; @cpos = 0; @prev = 0; @md = nil; @venc_size = nil; self; end
  def terminate; @pos = @string.bytesize; @cpos = nil; @md = nil; @venc_size = nil; self; end
  def beginning_of_line?
    @pos == 0 || @string.byteslice(@pos - 1, 1) == "\n"
  end
  alias bol? beginning_of_line?

  # --- anchored match at @pos -----------------------------------------------
  # Both Regexp and String patterns are accepted (String → literal match at the
  # current position, like CRuby StringScanner).  Returns [matched, md|nil] or nil.
  # Matches via Regexp#match(string, pos) + begin(0)==pos so there is NO O(n)
  # substring copy per scan (the naive `@string[@pos..]` slice made scanning a
  # large subject O(n^2)).
  # A Regexp match on a broken string raises (a String pattern does not).  The
  # validity is cached per (bytesize, encoding): valid_encoding? walks the string.
  def __check_encoding(pattern)
    return unless pattern.is_a?(Regexp)
    sz = @string.bytesize
    enc = @string.encoding
    unless @venc_size == sz && @venc_enc == enc
      @venc_size = sz; @venc_enc = enc; @venc_ok = @string.valid_encoding?; @venc_ei = @string.send(:__enc_idx)
    end
    raise ArgumentError, "invalid byte sequence in #{enc}" unless @venc_ok
  end
  private :__check_encoding

  # `\G(?:pat)`: the engine then tries only @pos.  Searching forward from @pos
  # and checking where the match began made every failing scan O(rest), so a
  # tokenizer was O(n^2) (w12 A09).  Cached by identity, bounded.
  G_CACHE = {}.compare_by_identity
  def self.__anchored(re)
    G_CACHE[re] ||= begin
      G_CACHE.clear if G_CACHE.size >= 4096
      src = re.source
      tail = (re.options & Regexp::EXTENDED) != 0 ? "\n)" : ")"
      if src.encoding.ascii_compatible?
        Regexp.new("\\G(?:#{src}#{tail}", re.options)
      else                                             # UTF-16/32: the wrapper must be in the source's encoding
        Regexp.new("\\G(?:".encode(src.encoding) + src + tail.encode(src.encoding), re.options)
      end
    end
  end

  def try(pattern)
    __check_encoding(pattern)
    # A String pattern still produces match data in CRuby (#matched? is true and
    # #[0] is the text), so it goes through an escaped Regexp.
    pattern = __coerce_pat(pattern)
    if pattern.is_a?(String) && __byte_mode?(pattern)
      m = __str_match(pattern, true) or return nil
      @md_base = 0
      return [m[0], m]
    end
    pattern = __to_pattern(pattern)
    if !@fixed_anchor && __anchored?(pattern)
      # \A / ^ / $ refer to the REST of the string unless fixed_anchor is set,
      # so those patterns have to match a real slice (the offset form below
      # would anchor them to the original string).
      m = pattern.send(:__match_byte, rest, 0)
      @md_base = @pos                    # m was taken on the rest: #pre_match puts the head back
      (m && m.begin(0) == 0) ? [m[0], m] : nil
    else
      # BYTE-offset match: converting @pos to a character index here walked the
      # subject on every scan, which made scanning a large string O(n^2).
      m = StringScanner.__anchored(pattern).send(:__match_byte, @string, @pos)
      @md_base = 0
      m ? [m[0], m] : nil
    end
  end
  private :try

  # Anchor detection is per-Regexp and memoized: the offset form of #match
  # avoids an O(n) slice per scan, and only anchored patterns give it up.
  # \A \G ^ outside a character class ("[^a]" is a negation, not an anchor: taking
  # it for one sent rexml's ATTLISTDECL_END down the slicing path).  The end anchors
  # $ \Z \z mean the same on the rest as on the whole string; counting them sliced
  # the rest on every scan (tinygql's `\#.*$`: O(n^2), 10.8x CRuby).
  def self.__anchor_in?(src)
    src = src.encode(Encoding::UTF_8) unless src.encoding.ascii_compatible?
    i = 0; n = src.length; depth = 0
    while i < n
      ch = src[i]
      if ch == "\\"
        return true if depth == 0 && i + 1 < n && "AG".include?(src[i + 1])
        i += 2
        next
      end
      if depth > 0
        if ch == "[" then depth += 1
        elsif ch == "]" then depth -= 1
        end
      elsif ch == "["
        depth = 1
        i += 1
        i += 1 if src[i] == "^"
        i += 1 if src[i] == "]"                        # a leading ] is a member
        next
      elsif ch == "^"
        return true
      elsif ch == "(" && (src[i + 1, 3] == "?<=" || src[i + 1, 3] == "?<!")   # a lookbehind must not see before the cursor (CRuby matches the rest)
        return true
      end
      i += 1
    end
    false
  end

  # scan/skip/check/match? take a Regexp or a String (which still produces match
  # data in CRuby, so it goes through an escaped Regexp); anything else is a
  # TypeError.
  # A String pattern is compared by bytes (strscan.c), also when its encoding differs from the subject's or it is broken
  # (a Regexp made from it would raise).  Same encoding and valid: the Regexp / C paths keep it.
  def __coerce_pat(pattern)
    return pattern if pattern.is_a?(Regexp)
    if !pattern.is_a?(String) && pattern.respond_to?(:to_str)
      pattern = pattern.to_str
    end
    unless pattern.is_a?(String)
      raise TypeError, "no implicit conversion of #{pattern.nil? || pattern == true || pattern == false ? pattern.inspect : pattern.class} into String"
    end
    if pattern.encoding != @string.encoding && Encoding.compatible?(@string, pattern).nil?
      raise Encoding::CompatibilityError, "incompatible character encodings: #{__enc_name(@string.encoding)} and #{__enc_name(pattern.encoding)}"
    end
    pattern
  end
  private :__coerce_pat

  def __byte_mode?(pattern)
    pattern.encoding != @string.encoding || !pattern.valid_encoding?
  end
  private :__byte_mode?

  # headonly: memcmp at the cursor; else the first occurrence from the cursor that starts a character.  nil or an SMatch.
  def __str_match(pattern, headonly)
    pb = pattern.b
    plen = pb.bytesize
    return nil if @pos > @string.bytesize
    utf8 = @string.encoding == Encoding::UTF_8
    return nil if utf8 && @pos < @string.bytesize && (@string.getbyte(@pos) & 0xC0) == 0x80   # not at a character head
    if headonly
      return nil unless @string.byteslice(@pos, plen).b == pb
      return SMatch.new(@string, @pos, plen)
    end
    rest = @string.byteslice(@pos, @string.bytesize - @pos).b
    from = 0
    while (i = rest.byteindex(pb, from))
      if utf8 && @pos + i < @string.bytesize && (@string.getbyte(@pos + i) & 0xC0) == 0x80
        from = i + 1                                       # inside a character
        next
      end
      return SMatch.new(@string, @pos + i, plen)
    end
    nil
  end
  private :__str_match

  def __to_pattern(pattern)
    return pattern if pattern.is_a?(Regexp)
    if !pattern.is_a?(String) && pattern.respond_to?(:to_str)
      pattern = pattern.to_str
    end
    unless pattern.is_a?(String)
      raise TypeError, "no implicit conversion of #{pattern.nil? || pattern == true || pattern == false ? pattern.inspect : pattern.class} into String"
    end
    if pattern.encoding != @string.encoding && Encoding.compatible?(@string, pattern).nil?   # a String pattern is compared as a string (CRuby)
      raise Encoding::CompatibilityError, "incompatible character encodings: #{__enc_name(@string.encoding)} and #{__enc_name(pattern.encoding)}"
    end
    (@str_re_cache ||= {})[pattern] ||= Regexp.new(Regexp.escape(pattern))
  end
  private :__to_pattern

  # rb_enc_inspect_name: BINARY is spelled out with its old name
  def __enc_name(enc) = enc == Encoding::BINARY ? "BINARY (ASCII-8BIT)" : enc.to_s
  private :__enc_name

  def __anchored?(re)
    @anchor_cache ||= {}
    c = @anchor_cache[re]
    return c unless c.nil?
    @anchor_cache[re] = StringScanner.__anchor_in?(re.source)
  end
  private :__anchored?

  # Pattern → its \G form, by identity, for a Regexp without anchors and a frozen
  # String (literals are one object); false = #try.  One lookup per scan instead of
  # the helper chain in #try, which was ~10x the match itself (ruby-bench ruby-json).
  FAST = {}.compare_by_identity
  def self.__fast(pat)
    FAST.clear if FAST.size >= 4096
    FAST[pat] =
      if pat.is_a?(Regexp)
        __anchor_in?(pat.source) ? false : __anchored(pat)
      elsif pat.is_a?(String) && pat.frozen?
        __anchored(Regexp.new(Regexp.escape(pat)))
      else
        false
      end
  end

  # EXPERIMENT SSCF: #scan / #skip / #[] are C methods (Class#__ss_install below; SSCAN's Regexp#_ss_scan on the \G form
  # remembered in the pattern, SSSTR's String#_ss_scan = memcmp at the cursor).  What C does not take comes here.
  def __scan_rb(pattern)
    pattern = __coerce_pat(pattern) unless pattern.is_a?(Regexp)
    if pattern.is_a?(String) && __byte_mode?(pattern)
      m = __str_match(pattern, true) or return (@md = nil)
      @md = m
      @md_base = 0
      s = m[0]
      @prev = @pos
      @pos += s.bytesize
      @cpos += s.length if @cpos
      return s
    end
    g = FAST[pattern]
    g = StringScanner.__fast(pattern) if g.nil?
    if g
      pattern.send(:__ss_g_set, g) if pattern.is_a?(Regexp)
      __check_encoding(pattern) unless @venc_ok && @venc_size == @string.bytesize && @venc_enc == @string.encoding
      m = g.send(:__match_byte, @string, @pos) or return (@md = nil)
      @md = m
      @md_base = 0
      s = m[0]
      @prev = @pos
      @pos += s.bytesize
      @cpos += s.length if @cpos
      return s
    end
    r = try(pattern) or return (@md = nil)
    @md = r[1]
    @prev = @pos
    @pos += r[0].bytesize
    @cpos += r[0].length if @cpos
    r[0]
  end

  def __skip_rb(pattern)
    s = __scan_rb(pattern)
    s && s.bytesize
  end
  private :__scan_rb, :__skip_rb

  def check(pattern)
    r = try(pattern)
    @md = r && r[1]
    r && r[0]
  end

  def match?(pattern)
    r = try(pattern)
    @md = r && r[1]
    r && r[0].bytesize
  end

  def scan_until(re)
    __check_encoding(re)
    re = __coerce_pat(re)
    if re.is_a?(String) && __byte_mode?(re)
      m = __str_match(re, false) or return (@md = nil)
      @md = m
      @md_base = 0
      b, stop_b = m.byteoffset(0)
      s = @string.byteslice(@pos, stop_b - @pos)
      @prev = @pos
      @pos = stop_b
      @cpos = nil
      return s
    end
    if !@fixed_anchor && re.is_a?(Regexp) && __anchored?(re)
      sub = rest
      m = re.send(:__match_byte, sub, 0) or return (@md = nil)
      @md = m
      @md_base = @pos
      stop_b = @pos + m.byteoffset(0)[1]
      ncp = nil
    else
      m = __to_pattern(re).send(:__match_byte, @string, @pos) or return (@md = nil)
      @md = m
      @md_base = 0
      stop_b = m.byteoffset(0)[1]        # end of the match, absolute bytes
      ncp = nil                          # character cursor is recomputed on demand
    end
    s = @string.byteslice(@pos, stop_b - @pos)
    @prev = @pos
    @pos = stop_b
    @cpos = ncp
    s
  end

  def skip_until(re)
    s = scan_until(re)
    s && s.bytesize
  end

  def getch
    return nil if eos?
    # Slice by BYTES: @string[__cpos] walked the subject from the start on every
    # call, which made scanning a large multibyte string O(n^2).  No character is
    # wider than 4 bytes in any encoding koruby knows, so the first character of
    # a 4-byte window is always whole.
    c = @string.byteslice(@pos, 4)[0]
    @prev = @pos
    @pos += c.bytesize
    @cpos += 1 if @cpos
    @md = c
    c
  end

  # #peek counts BYTES (CRuby), so a multibyte character can be cut in half.
  def peek(n)
    n = n.to_int if !n.is_a?(Integer) && n.respond_to?(:to_int)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(n)} into Integer" unless n.is_a?(Integer)
    raise ArgumentError, "negative string size (or size too big)" if n < 0
    @string.byteslice(@pos, n) || ""
  end
  alias peep peek

  # #getch / #get_byte also set the last-match state, but with no capture groups;
  # those store the read text directly in @md instead of a MatchData.
  def __aref_rb(i)
    return nil unless @md
    unless i.is_a?(Integer) || i.is_a?(String) || i.is_a?(Symbol)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(i)} into Integer" unless i.respond_to?(:to_int)
      i = i.to_int
    end
    if @md.is_a?(String)
      raise IndexError, "undefined group name reference: #{i}" unless i.is_a?(Integer)
      return i == 0 || i == -1 ? @md.dup : nil
    end
    if i.is_a?(Integer) && i < 0   # strscan.c: -n is group 0 (MatchData#[] gives nil for it)
      i += @md.size
      return nil if i < 0
    end
    @md[i]
  end

  private :__aref_rb
  send(:__ss_install)

  def matched;    @md && (@md.is_a?(String) ? @md.dup : @md[0]); end
  def matched?;   !@md.nil?; end
  def pre_match
    return nil unless @md
    return @string.byteslice(0, @pos - @md.bytesize) if @md.is_a?(String)
    @md_base.to_i > 0 ? @string.byteslice(0, @md_base) + @md.pre_match : @md.pre_match
  end
  def post_match; @md && (@md.is_a?(String) ? rest : @md.post_match); end

  def __matched_size_rb; @md && (@md.is_a?(String) ? @md.bytesize : @md[0].bytesize); end   # EXPERIMENT SSMSZ: #matched_size's miss
  private :__pos_set_rb, :__matched_size_rb
  def size;         @md && (@md.is_a?(String) ? 1 : @md.size); end
  def captures;     @md && (@md.is_a?(String) ? [] : @md.captures); end
  def named_captures; @md && !@md.is_a?(String) ? @md.named_captures : {}; end

  # values_at(*idx) — the given capture groups (nil when nothing matched).
  def values_at(*idx)
    return nil unless @md
    idx.map { |i| self[i] }
  end

  # check_until — scan_until without moving the pointer.
  def check_until(re)
    save = @pos
    r = scan_until(re)
    @pos = save
    r
  end

  # peek_byte / scan_byte — the byte at the pointer as an Integer.
  def peek_byte
    b = @string.byteslice(@pos, 1)
    b && !b.empty? ? b.getbyte(0) : nil
  end

  def scan_byte
    b = get_byte
    b && !b.empty? ? b.getbyte(0) : nil
  end

  # scan_integer(base: 10) — an optionally-signed integer literal in `base`.
  def scan_integer(base: 10)
    unless @string.encoding.ascii_compatible?
      raise Encoding::CompatibilityError,
            "ASCII incompatible encoding: #{@string.encoding.name}"
    end
    digits = case base
             when 10 then "[0-9]"
             when 16 then "(?:0[xX])?[0-9a-fA-F]"
             else raise ArgumentError, "Unsupported integer base: #{base}, expected 10 or 16"
             end
    s = scan(/[+-]?#{digits}+/) or return nil
    Integer(s, base)
  end

  # get_byte — one BYTE (unlike #getch, which is a character).
  def get_byte
    b = @string.byteslice(@pos, 1)
    return nil if b.nil? || b.empty?
    @prev = @pos
    @pos += 1
    @cpos = nil                                       # may land mid-character
    @md = b
    b
  end
  alias getbyte get_byte

  # scan_full(pattern, advance_pointer_p, return_string_p)
  def scan_full(pattern, advance_pointer_p = true, return_string_p = true)
    save = @pos
    savec = @cpos
    r = scan(pattern)
    (@pos = save; @cpos = savec) unless advance_pointer_p
    return nil if r.nil?
    return_string_p ? r : r.bytesize
  end

  # search_full(pattern, advance_pointer_p, return_string_p)
  def search_full(pattern, advance_pointer_p = true, return_string_p = true)
    save = @pos
    savec = @cpos
    r = scan_until(pattern)
    (@pos = save; @cpos = savec) unless advance_pointer_p
    return nil if r.nil?
    return_string_p ? r : r.bytesize
  end

  # << / concat — append to the scanned string (position untouched).
  def concat(str)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(str)} into String" unless str.is_a?(String)
    @string << str                                     # the caller's String grows too (FrozenError if frozen)
    self
  end
  alias << concat

  # unscan — undo the last match (CRuby raises when there is none).
  def unscan
    @string.bytesize                                  # an uninitialized scanner raises here instead of being half-reset below
    raise StringScanner::Error, "unscan failed: previous match record not exist" unless @md
    @pos = @prev
    @cpos = nil
    @md = nil
    self
  end

  def exist?(pattern)
    save = @pos
    savec = @cpos
    r = skip_until(pattern)
    @pos = save
    @cpos = savec
    r
  end

  def rest?; !eos?; end
  def charpos; __cpos; end

  # CRuby shows at most 5 bytes on each side of the pointer, String#dump-ed.
  def inspect
    return "#<StringScanner (uninitialized)>" if UNINIT.equal?(@string)
    return "#<StringScanner fin>" if eos?
    len = @string.bytesize
    tail = len - @pos > 5 ? @string.byteslice(@pos, 5) + "..." : rest
    return "#<StringScanner #{@pos}/#{len} @ #{tail.b.dump}>" if @pos == 0
    head = @pos > 5 ? "..." + @string.byteslice(@pos - 5, 5) : @string.byteslice(0, @pos)
    "#<StringScanner #{@pos}/#{len} #{head.b.dump} @ #{tail.b.dump}>"
  end
  private_constant :UNINIT, :UninitValue, :Regs, :G_CACHE, :FAST
end

ScanError = StringScanner::Error unless defined?(ScanError)
