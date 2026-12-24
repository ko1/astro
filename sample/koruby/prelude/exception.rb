# Exception message helpers.
module Kernel
  # how a TypeError names a value (type_err_cname): nil / true / false by value, else its class
  def self.__cname(v) = nil.equal?(v) ? "nil" : true.equal?(v) ? "true" : false.equal?(v) ? "false" : __cls(v)
  # a BasicObject argument has no #class / #respond_to? / #inspect: C checks (rb_check_funcall, rb_obj_class) never call them, so prelude code goes through these (w78a)
  def self.__cls(v) = (@__um_class ||= Kernel.instance_method(:class)).bind_call(v)
  # rb_obj_respond_to: a user's #respond_to? is called (arity 1 gets no priv flag); a BasicObject has none, so Kernel's answers
  def self.__resp(v, m, priv = false)
    rt = (@__um_resp ||= Kernel.instance_method(:respond_to?))
    return rt.bind_call(v, m, priv) unless rt.bind_call(v, :respond_to?, true)
    v.__send__(:respond_to?, *(v.method(:respond_to?).arity == 1 ? [m] : [m, priv]))
  end
  # StringValue: #to_str once; none is "no implicit conversion", a non-String answer (nil too) "can't convert X into String (X#to_str gives Y)"
  def self.__string_value(v)
    return v if String === v
    raise TypeError, "no implicit conversion of #{__cname(v)} into String" unless __resp(v, :to_str)
    r = v.to_str
    raise TypeError, "can't convert #{__cname(v)} into String (#{__cname(v)}#to_str gives #{__cname(r)})" unless String === r
    r
  end
  # rb_to_int / NUM2LONG: #to_int once; no #to_int is a TypeError (not a NoMethodError), a non-Integer result a TypeError
  def self.__to_int(v)
    return v if Integer === v
    raise TypeError, "no implicit conversion of #{__cname(v)} into Integer" unless __resp(v, :to_int)
    r = v.to_int
    raise TypeError, "can't convert #{__cname(v)} into Integer (#{__cname(v)}#to_int gives #{__cname(r)})" unless Integer === r
    r
  end
  # NUM2LONG / NUM2INT: rb_to_int, then the range check (a Float truncates, one no long holds is a RangeError of its own)
  def self.__num2long(v)
    if Float === v
      raise RangeError, "float #{format('%-.10g', v)} out of range of integer" unless v.finite? && v >= -(2**63) && v < 2**63
      return v.to_i
    end
    r = __to_int(v)
    raise RangeError, "bignum too big to convert into 'long'" unless r >= -(2**63) && r < 2**63
    r
  end
  # NUM2ULONG: a negative long wraps; a Float in (LONG_MIN - 1, ULONG_MAX + 1) truncates (rb_num2ulong_internal / rb_big2ulong)
  def self.__num2ulong(v)
    if Float === v
      raise RangeError, "float #{format('%-.10g', v)} out of range of integer" unless v.finite? && v > -(2**63) - 1 && v < 2**64
      return v.to_i
    end
    r = __to_int(v)
    raise RangeError, "bignum too big to convert into 'unsigned long'" if r >= 2**64 || r <= -(2**64)
    raise RangeError, "bignum out of range of unsigned long" if r < -(2**63)
    r
  end
  def self.__num2int(v)
    r = __num2long(v)
    raise RangeError, "integer #{r} too big to convert to 'int'" if r > 2**31 - 1
    raise RangeError, "integer #{r} too small to convert to 'int'" if r < -(2**31)
    r
  end
end

class Exception
  alias_method :method_missing, :method_missing
  private :method_missing

  # koruby keeps an exception's internals in these ivars; CRuby's are hidden (NameError#instance_variables is [])
  KORB_INTERNAL_IVARS__ = %i[@__name @__has_recv @__receiver @__args @__key @__priv_call @__lvars @__status @__path
                             @__matchee @__callee @__caller @__exc @__bt_locs @__bt_orig @__deco_loaded @__utfmt
                             @__errno @__signo @__signm @__result @__source_encoding_name @__destination_encoding_name
                             @__error_char @__error_bytes @__readagain_bytes @__incomplete_input].freeze
  def instance_variables
    v = super - KORB_INTERNAL_IVARS__
    is_a?(UncaughtThrowError) ? v - [:@tag, :@value] : v   # CRuby keeps these two hidden
  end
  # true when stderr is a terminal — the default for :highlight.
  def self.to_tty?
    $stderr.tty?
  rescue StandardError
    false
  end

  def detailed_message(highlight: false, **opts)
    unless highlight == true || highlight == false
      raise ArgumentError, "expected true or false as highlight: #{highlight.inspect}"
    end
    # CRuby 4.1 (Feature #21951): did_you_mean and error_highlight are autoloaded and
    # only required on the first detailed_message; re-dispatch once so the decorators
    # they prepend answer.
    unless Exception.instance_variable_get(:@__deco_loaded)
      Exception.instance_variable_set(:@__deco_loaded, true)
      fs = [Object.autoload?(:ErrorHighlight), Object.autoload?(:DidYouMean), Object.autoload?(:SyntaxSuggest)].compact   # CRuby's order (error.c require_decoration_gems)
      unless fs.empty?
        # re-dispatch only when this was the receiver's own #detailed_message, not a
        # user override that reached here through super (it would decorate twice)
        redispatch = method(:detailed_message).owner == Exception
        fs.each do |f|
          require f
        rescue Exception
          nil
        end
        return detailed_message(highlight: highlight, **opts) if redispatch && method(:detailed_message).owner != Exception
      end
    end
    m = message
    m = m.to_str if !m.is_a?(String) && m.respond_to?(:to_str)
    m = '' unless m.is_a?(String)   # a message that is not a String (nil, Symbol, Integer) decorates as empty: just the class (CRuby)
    cls = self.class; cn = cls.name
    if m.empty?
      text = cls.equal?(RuntimeError) ? 'unhandled exception' : (cn || cls.to_s)
      return highlight ? "\e[1;4m#{text}\e[m" : text
    end
    # the class name goes at the end of the FIRST line; what follows the first
    # newline is kept as it is, trailing newlines too (CRuby's rb_decorate_message)
    nl = m.b.index("\n")
    first = nl ? m.byteslice(0, nl) : m
    tail = nl ? m.byteslice(nl + 1, m.bytesize - nl - 1) : ""
    head = if cn.nil?
             highlight ? "\e[1m#{first}\e[m" : first
           elsif highlight
             "\e[1m#{first} (\e[1;4m#{cn}\e[m\e[1m)\e[m"
           else
             "#{first} (#{cn})"
           end
    return head if tail.empty?
    return "#{head}\n#{tail}" unless highlight
    enc = tail.encoding
    "#{head}\n" + tail.b.split("\n", -1).map { |l| l.empty? ? l : "\e[1m#{l.force_encoding(enc)}\e[m" }.join("\n")
  end

  # the message the top-level error printer shows (main.c): #detailed_message with
  # highlight when stderr is a terminal; nil on anything unusable
  def __korb_report_message
    dm = begin
      detailed_message(highlight: Exception.to_tty?)
    rescue Exception
      nil
    end
    dm = dm.to_str if !dm.nil? && !dm.is_a?(String) && dm.respond_to?(:to_str)
    dm.is_a?(String) ? dm : (self.class.name || self.class.to_s)   # unusable → the class alone (CRuby)
  rescue Exception
    nil
  end
  private :__korb_report_message

  # a Thread's report: #detailed_message without error_highlight's spot (it parses the source with Prism, whose
  # serialize.rb requires stringio: `defined?(StringIO)` would turn "constant" after a thread died; CRuby's does not)
  def __korb_thread_report_message
    ps = method(:detailed_message).parameters
    kw = (ps.any? { |pt| pt[0] == :keyrest || (pt[0] == :key && pt[1] == :error_highlight) }) ? { error_highlight: false } : {}
    dm = begin
      detailed_message(highlight: Exception.to_tty?, **kw)
    rescue Exception
      nil
    end
    dm = dm.to_str if !dm.nil? && !dm.is_a?(String) && dm.respond_to?(:to_str)
    dm.is_a?(String) ? dm : (self.class.name || self.class.to_s)
  rescue Exception
    nil
  end
  private :__korb_thread_report_message

  def full_message(highlight: nil, order: nil, **opts)
    unless highlight.nil? || highlight == true || highlight == false
      raise ArgumentError, "expected true or false as highlight: #{highlight.inspect}"
    end
    unless order.nil? || order == :top || order == :bottom
      raise ArgumentError, "expected :top or :bottom as order: #{order.inspect}"
    end
    hl = highlight.nil? ? Exception.to_tty? : highlight
    order = :top if order.nil?
    dopts = opts.merge(highlight: hl)
    # a never-raised exception has no backtrace: CRuby prints only the position of
    # this call, labelled as the full_message frame itself
    site = caller_locations(1, 1)&.first
    site_bt = site ? ["#{site.path}:#{site.lineno}:in 'full_message'"] : []
    chunk = lambda do |exc|
      bt = exc.backtrace
      raise TypeError, "backtrace must be an Array of String or an Array of Thread::Backtrace::Location" unless bt.nil? || Array === bt
      bt = site_bt if bt.nil? || bt.empty?
      dm = exc.respond_to?(:detailed_message) ? exc.detailed_message(**dopts) : nil
      dm = dm.to_str if !dm.nil? && !dm.is_a?(String) && dm.respond_to?(:to_str)
      if dm.nil? || !dm.is_a?(String)          # nil / unusable → just the class name
        cn = exc.class.name || exc.class.to_s
        dm = hl ? "\e[1;4m#{cn}\e[m" : cn
      end
      body = bt[0] ? "#{bt[0]}: #{dm}" : dm
      rest = bt.length > 1 ? bt[1..-1] : []
      [body, rest]
    end
    # cause chain: self が最初、cause を辿って古いものへ (CRuby order)
    chain = [self]
    seen = {self.object_id => true}
    e = self
    while (cs = e.cause) && !seen[cs.object_id]
      chain << cs; seen[cs.object_id] = true; e = cs
    end
    sections = chain.map { |exc| chunk.call(exc) }
    limit = Thread::Backtrace.limit
    if order == :bottom
      lines = [hl ? "\e[1mTraceback\e[m (most recent call last):" : "Traceback (most recent call last):"]
      sections.reverse_each do |body, rest|
        shown = limit >= 0 && rest.length > limit + 1 ? limit : rest.length
        w = rest.length.to_s.length          # CRuby numbers the lines, the outermost first
        i = rest.length
        while i > rest.length - shown
          lines << "\t#{i.to_s.rjust(w)}: from #{rest[i - 1]}"
          i -= 1
        end
        lines << "\t ... #{rest.length - shown} levels..." if shown < rest.length
        lines << body
      end
    else
      lines = []
      sections.each do |body, rest|
        lines << body
        shown = limit >= 0 && rest.length > limit + 1 ? limit : rest.length
        rest.first(shown).each { |l| lines << "\tfrom #{l}" }
        lines << "\t ... #{rest.length - shown} levels..." if shown < rest.length
      end
    end
    s = lines.join("\n") + "\n"
    s.ascii_only? ? s.b : s   # CRuby: BINARY while ASCII
  end
  # The positions of #backtrace as Location objects.  Memoized because CRuby
  # hands out the same Array every time (a caller may mutate it in place).
  def backtrace_locations
    return @__bt_locs if @__bt_locs
    raw = __backtrace_locations_raw
    if raw == false   # set_backtrace was given Strings: CRuby keeps no positions, except those of an earlier raise
      orig = instance_variable_get(:@__bt_orig)
      return nil unless orig
      raw = orig.map { |s| s.is_a?(String) ? Thread::Backtrace::Location.__new(s) : s }
    end
    unless raw
      b = Exception.instance_method(:backtrace).bind_call(self)   # CRuby keeps its own positions, not what an overriding #backtrace answers
      return nil if b.nil?
      raw = b.map { |s| s.is_a?(String) ? Thread::Backtrace::Location.__new(s) : s }
    end
    # the raising position knows its exception: RubyVM::AbstractSyntaxTree.node_id_for_backtrace_location
    # picks the node by the exception's name (koruby's positions carry no node id)
    raw[0].instance_variable_set(:@__exc, self) if raw[0].is_a?(Thread::Backtrace::Location) && !raw[0].frozen?
    # each position knows the one it called (#source_range picks the call by that name) and its caller
    # (a C method's position is in its caller's code)
    raw.each_with_index do |l, i|
      next unless l.is_a?(Thread::Backtrace::Location) && !l.frozen?
      l.instance_variable_set(:@__callee, raw[i - 1]) if i > 0
      l.instance_variable_set(:@__caller, raw[i + 1]) if i + 1 < raw.size
    end
    @__bt_locs = raw
  end

  # no arg → self; with a message → a clone with the message replaced (CRuby
  # runs Exception#initialize on the clone, never the subclass's #initialize).
  def exception(*args)
    return self if args.empty? || (args.size == 1 && args[0].equal?(self))
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..1)" if args.size > 1
    e = clone
    Exception.instance_method(:initialize).bind_call(e, *args)
    e
  end
  def self.exception(*args); new(*args); end   # Class-level Exception.exception(msg) == new(msg)
  # Equal iff same object, or same class + message + backtrace; an object of
  # another class is first converted with its #exception (CRuby exc_equal), so a
  # delegator of an exception compares equal to it.
  def ==(other)
    return true if equal?(other)
    unless self.class == other.class
      return false unless other.respond_to?(:exception)
      other = (other.exception rescue nil)
      return false unless self.class == other.class
    end
    message == other.message && backtrace == other.backtrace
  end
end
class Thread
  class Backtrace
    # --backtrace-limit=N, or -1 when the option was not given.
    def self.limit = __backtrace_limit
    # A backtrace position.  koruby builds backtraces as "path:lineno:in 'label'"
    # strings, so a Location is that string with the three fields split back out.
    class Location
      class << self   # made only by #caller_locations / #backtrace_locations (CRuby has no Location.new)
        alias_method :__new, :new
        undef_method :new
      end
      def initialize(str)
        @str = str
        i = str.rindex(":in '")
        if i
          head = str[0, i]
          @label = str[(i + 5)..-2]
        else
          head = str
          @label = nil
        end
        j = head.rindex(':')
        if j && head[(j + 1)..-1] =~ /\A-?\d+\z/   # eval(str, file, -100) reports negative lines
          @path = -head[0, j]   # frozen and shared, as CRuby's iseq path
          @lineno = head[(j + 1)..-1].to_i
        else
          @path = -head
          @lineno = 0
        end
      end
      attr_reader :path, :lineno, :label

      # The label without the "block (N levels) in " prefix and the owner it is
      # qualified by: "block in C#foo" and "C.foo" both give "foo".
      def base_label
        l = @label
        return nil if l.nil?
        l = l.sub(/\Ablock (\(\d+ levels\) )?in /, '')
        k = [l.rindex('#'), l.rindex('.')].compact.max
        k ? l[(k + 1)..-1] : l
      end

      # The path the file resolved to when it was read (CRuby bakes it into the
      # iseq), so a later Dir.chdir or unlink cannot change the answer.  nil for
      # a position with no file behind it: -e, <internal:...>, an eval filename.
      def absolute_path
        return nil if @path.nil? || @path.empty? || @path.start_with?('<') || @path == '-e'
        __source_abs_path(@path)
      end

      def to_s = @str
      def inspect = @str.inspect

      # Ruby 4.1: the precise extent of the operation this frame was running (lib/koruby/backtrace_node.rb)
      # the Prism node of this position, found again in the source (lib/koruby/backtrace_node.rb)
      def syntax_tree   # nil where CRuby keeps no source (-e, eval) or it changed
        require "koruby/backtrace_node"
        src, first_line = Koruby::BacktraceNode.tree_source_of(path, absolute_path)
        src && Koruby::BacktraceNode.find(self, src, first_line)
      end

      private def __syntax_node
        require "koruby/backtrace_node"
        src, first_line = Koruby::BacktraceNode.source_of(path, absolute_path)
        src && Koruby::BacktraceNode.find(self, src, first_line)
      end

      def source_range
        node = __syntax_node
        return nil unless node
        l = node.location
        abs = Koruby::BacktraceNode.eval_path?(path) ? nil : absolute_path
        Ruby::SourceRange.__send__(:__build, [path, l.start_line, l.start_column, l.end_line, l.end_column, abs])
      end
    end
  end
end

module Kernel
  # Module#const_source_location of a constant CRuby's extension library defines in C, else nil: line 0 (irb: "Defined
  # in binary file") at koruby's own Ruby file for it, or at the .so's path when koruby defines it in C
  def self.__ext_const_loc(owner, name, file)
    require "koruby/ext_consts"
    key = owner.nil? || owner.equal?(Object) ? name.to_s : "#{Module.instance_method(:name).bind_call(owner)}::#{name}"
    so = Kernel.instance_variable_get(:@__korb_ext_consts)[key] or return nil
    return [file, 0] if file
    require "rbconfig"
    [File.join(RbConfig::CONFIG["archdir"], so), 0]
  end

  # SCRIPT_LINES__[path] = the file's lines, tagged with its magic-comment encoding
  def self.__script_lines(path, src)
    head = src.b.lines.first(2).join
    enc = head[/coding[:=]\s*([\w.-]+)/, 1]
    enc = (Encoding.find(enc) rescue nil) if enc
    src.force_encoding(enc || Encoding::UTF_8)
    ::SCRIPT_LINES__[path] = src.lines
  end

  # "loading in progress" with where the circular require is and the chain of requires below it, outermost first
  def self.__warn_circular_require(path)
    locs = caller_locations(0) || []
    pre = locs[0] ? "#{locs[0].path}:#{locs[0].lineno}: " : ""
    msg = +"#{pre}warning: loading in progress, circular require considered harmful - #{path}\n"
    locs.reverse_each { |l| msg << "\tfrom #{l.path}:#{l.lineno}:in  '#{l.base_label}'\n" }   # (rb_backtrace_each's form)
    Warning.warn(msg)
  end

  # rb_obj_inspect for a core value with ivars, reached through Kernel#inspect (bind_call / alias / super)
  def self.__obj_inspect_default(o)
    ivs = Kernel.instance_method(:instance_variables).bind_call(o).reject { |iv| iv.start_with?("@!") }   # Struct members
    base = Kernel.instance_method(:to_s).bind_call(o)
    return base if ivs.empty?
    getter = Kernel.instance_method(:instance_variable_get)
    "#{base.chop} #{ivs.map { |iv| "#{iv}=#{getter.bind_call(o, iv).inspect}" }.join(", ")}>"
  end
end

module Kernel
  # caller() with each position wrapped in a Thread::Backtrace::Location.
  # __caller_strings drops this frame itself, so the arguments mean what they
  # would to a caller() written at the call site.
  private def caller_locations(*args)
    strs = __caller_strings(*args)
    strs && strs.map { |s| Thread::Backtrace::Location.__new(s) }
  end
end

module Warning
  # The categories CRuby knows, each off by default.  An unknown name is an
  # error rather than a silent false, so a typo does not quietly disable.
  CATEGORIES__ = { deprecated: false, experimental: true, performance: false,
                   strict_unused_block: false }
  # Hash's own methods, taken now: the performance warning for `class Hash; undef []` fires while Hash#[] is gone
  HASH_GET__ = Hash.instance_method(:[])
  HASH_SET__ = Hash.instance_method(:[]=)
  HASH_KEY__ = Hash.instance_method(:key?)
  private_constant :HASH_GET__, :HASH_SET__, :HASH_KEY__
  def self.__category!(category)
    raise TypeError, "wrong argument type #{category.class} (expected Symbol)" unless category.is_a?(Symbol)
    raise ArgumentError, "unknown category: #{category}" unless HASH_KEY__.bind_call(CATEGORIES__, category)
    category
  end
  def self.categories; CATEGORIES__.keys.sort; end
  def self.[](category); HASH_GET__.bind_call(CATEGORIES__, __category!(category)); end
  def self.[]=(category, flag); HASH_SET__.bind_call(CATEGORIES__, __category!(category), flag ? true : false); flag; end
  # #warn is an *instance* method made available on the module by `extend self`,
  # exactly as CRuby has it: that is what makes Warning.method(:warn).owner
  # Warning (not its singleton) and lets a program reopen `module Warning` and
  # call `super`.
  # A categorised warning is suppressed when its category flag is off (CRuby).
  def warn(msg, category: nil)
    raise TypeError, "wrong argument type #{Kernel.__cname(msg)} (expected String)" unless String === msg
    raise Encoding::CompatibilityError, "ASCII incompatible encoding: #{msg.encoding}" unless msg.encoding.ascii_compatible?
    return nil if category && HASH_GET__.bind_call(CATEGORIES__, Warning.__category!(category)).equal?(false)   # a non-Symbol / unknown one raises (CRuby)
    # #write, not #print: CRuby's rb_write_error_str writes, and a replacement
    # $stderr that only counts writes (rspec-support's StdErrSplitter) must see it
    $stderr.write(msg) if $stderr
    nil
  end
  extend self
  # categorised warnings from C (deprecated / performance): category: goes to a Warning.warn that is not arity 1 (CRuby)
  def self.__korb_warn_cat(msg, category)
    Warning.respond_to?(:warn) && Warning.method(:warn).arity != 1 ? Warning.warn(msg, category: category) : Warning.warn(msg)
  end
  private_class_method :__korb_warn_cat
end

module Kernel
  # Kernel#warn builds one String from its arguments and hands it to
  # Warning.warn, which is the hook programs override.  `category:` is only
  # forwarded when the (possibly redefined) Warning.warn accepts keywords, and
  # the delegation is skipped when self *is* Warning so a `super` inside a
  # redefined Warning.warn cannot recurse.
  private def warn(*msgs, uplevel: nil, category: nil)
    return nil if $VERBOSE.nil?
    prefix = nil
    unless uplevel.nil?
      unless uplevel.is_a?(Integer)
        raise TypeError, "no implicit conversion of #{Kernel.__cname(uplevel)} into Integer" unless uplevel.respond_to?(:to_int)
        uplevel = uplevel.to_int
        raise TypeError, "can't convert to Integer" unless uplevel.is_a?(Integer)
      end
      raise ArgumentError, "negative level (#{uplevel})" if uplevel < 0
      # uplevel: 0 is the caller of #warn; index 0 of the list is #warn itself.
      # A level past the bottom of the stack keeps the "warning: " prefix but
      # names no position (CRuby).
      # `<internal:` frames (core methods written in Ruby, rubygems' require) are not counted (CRuby)
      locs = ::Kernel.caller_locations(1) || []   # not self's: a BasicObject (Delegator) would detour via method_missing
      locs = locs.reject { |l| l.path.start_with?("<internal:") } if locs.any? { |l| l.path.start_with?("<internal:") }
      loc = locs[uplevel]
      prefix = loc ? "#{loc.path}:#{loc.lineno}: warning: " : "warning: "
    end
    unless category.nil?
      raise TypeError, "no implicit conversion of #{Kernel.__cname(category)} into Symbol" unless category.respond_to?(:to_sym)
      category = category.to_sym
      # the category gate lives here (CRuby): a disabled category never reaches
      # Warning.warn at all
      return nil unless Warning[category]
    end
    return nil if msgs.empty?
    msg = +""
    append = ->(m) do                         # an Array argument prints one element per line (like puts)
      if m.is_a?(Array)
        m.each { |e| append.call(e) }
      else
        s = m.to_s
        msg << s
        msg << "\n" unless s.end_with?("\n")
      end
    end
    msgs.each { |m| append.call(m) }
    msg = prefix + msg if prefix
    return ($stderr.write(msg) if $stderr) && nil if equal?(Warning)
    # CRuby's rule verbatim: a Warning.warn of arity 1 takes the message alone;
    # anything else is handed the category keyword too.
    if Warning.respond_to?(:warn) && Warning.method(:warn).arity != 1   # undefined: the call below is the NoMethodError
      Warning.warn(msg, category: category)
    else
      Warning.warn(msg)
    end
    nil
  end
  module_function :warn      # CRuby exposes it both ways: private Kernel#warn and public Kernel.warn
end
class Object
  # CRuby's copy chain: #dup calls #initialize_dup and #clone calls
  # #initialize_clone, and both default to #initialize_copy.
  private def initialize_dup(orig); initialize_copy(orig); self; end
  private def initialize_clone(orig, freeze: nil)
    ::Kernel.raise ArgumentError, "unexpected value for freeze: #{freeze.class}" unless nil.equal?(freeze) || true.equal?(freeze) || false.equal?(freeze)
    initialize_copy(orig); self
  end

  # Lazy: the underlying `meth` runs only when the returned Enumerator is
  # driven, so `obj.to_enum.lazy...first(n)` never over-iterates and a `meth`
  # that raises does so at iteration time, not at to_enum time (matches CRuby).
  def to_enum(meth = :each, *args, &sz_block)
    this = self
    unless Symbol === meth   # CRuby takes a String or a #to_str object as the name (rb_check_id)
      s = String === meth ? meth : (Kernel.__resp(meth, :to_str) ? meth.to_str : nil)
      raise TypeError, "#{meth.inspect} is not a symbol nor a string" unless s.is_a?(String)
      meth = s.to_sym
    end
    # #size is nil unless a size block was given, and that block stays deferred
    # (#size calls it, not to_enum).  CRuby has no size function for a plain
    # to_enum: only the builtins that build their own enumerator know a size.
    # y.yield (not y <<) so the source's `yield` sees what the consumer sent
    # back — that is what Enumerator#feed sets.
    # CRuby's #to_a / #force are Enumerable's, so they drive `self.each` — an
    # `each` defined on the *enumerator* (a singleton) is what runs.  Consult it
    # only when the receiver has no such method, so the usual path is unchanged.
    sz = (sz_block && !args.empty?) ? proc { sz_block.call(*args) } : sz_block   # the size block sees the args (CRuby)
    e = Enumerator.new(sz) { |y|
      src = (this.respond_to?(meth, true) || !e.respond_to?(meth, true)) ? this : e   # neither: the receiver's NoMethodError / method_missing
      src.__send__(meth, *args) { |*vs| y.yield(*vs) }
    }
    e.send(:__set_source, this, meth, args)                        # Enumerator#each(*extra) re-drives the source
    e
  end
  # keywords must survive the trip through `args` (CRuby's to_enum is C and does
  # the same).  Module#ruby2_keywords is defined later in the prelude, so call the
  # primitive it wraps.
  __set_ruby2_keywords(self, :to_enum)
  alias_method :enum_for, :to_enum    # CRuby: the same definition, not a copy

  private def __then_enum = to_enum(:then) { 1 }   # #then / #yield_self without a block

  # What a block-less builtin returns: CRuby's own enumerator for `meth`, whose
  # #size is the receiver's — except for the predicate-driven ones, where how
  # many elements survive is not knowable up front.
  private def __to_enum_sized(meth, *args)   # ruby2_keywords below
    meth = meth.name.delete_prefix("__enum_").to_sym if meth.name.start_with?("__enum_")   # Range's builtins call the Enumerable alias: the enumerator is the builtin's own
    e = to_enum(meth, *args)
    return e unless respond_to?(:size) && (args.empty? || meth == :each_with_object || meth == :each_entry || meth == :each_with_index || meth == :reverse_each || meth == :each_slice || meth == :each_cons)   # each_with_object's arg is the memo; the others' args go to #each, so the size stays the receiver's
    case meth
    when :find, :detect, :find_index, :index, :take_while, :drop_while then e   # Array#index is find_index's alias in CRuby
    when :each_slice then to_enum(meth, *args) { k = args[0].to_int; (z = size) && (z + k - 1) / k }   # n is converted when #size asks (enum_each_slice_size), not at creation
    when :each_cons then to_enum(meth, *args) { k = args[0].to_int; (z = size) && [z - k + 1, 0].max }
    else to_enum(meth, *args) { size }   # live: CRuby re-asks the receiver on each #size
    end
  end
  __set_ruby2_keywords(self, :__to_enum_sized)
end
class String
  # String#each_char / each_byte / … without a block: reads the string when it runs (CRuby), with its size
  private def __str_enum(meth, *args)
    case meth
    when :each_byte then to_enum(meth, *args) { bytesize }
    when :each_line then to_enum(meth, *args)
    when :each_grapheme_cluster then to_enum(meth, *args) { grapheme_clusters.size }
    else to_enum(meth, *args) { size }
    end
  end
  __set_ruby2_keywords(self, :__str_enum)
end
class Object

  def display(port = $stdout)
    port.write(to_s)
    nil
  end
end
# Errno::* — one SystemCallError subclass per errno the platform defines, built
# from the C table so the raise side (korb_errno_name) and the constants can
# never drift apart.  Each class carries its number as ::Errno, like CRuby.
class SystemCallError < StandardError
  # errno 引数の coercion (Float 切り捨て / 実数 Complex / #to_int)。
  def self.__scerr_num(errno)
    case errno
    when nil then nil
    when Integer then errno
    when Float then errno.to_i
    when Complex
      raise RangeError, "can't convert #{errno} into Integer" unless errno.imaginary == 0
      errno.real.to_i
    else
      unless errno.respond_to?(:to_int)
        raise TypeError, "no implicit conversion of #{Kernel.__cname(errno)} into Integer"
      end
      errno.to_int
    end
  end
  def self.__scerr_fix1?(args) = args.size == 1 && args[0].is_a?(Integer) && args[0].bit_length < 63   # a Bignum is a message (CRuby FIXNUM_P)
  # SystemCallError.new は errno に対応する Errno::* クラスを返す (CRuby)。
  def self.new(*args)
    if self == SystemCallError
      raise ArgumentError, "wrong number of arguments (given 0, expected 1..3)" if args.empty?
      num = __scerr_fix1?(args) ? args[0] : __scerr_num(args[1])
      cls = num && Errno.send(:const_get, :BY_NUM__)[num]
      if cls   # not cls.new: its Errno arity check below is for a direct call
        o = cls.allocate
        # SystemCallError.new(2): the number only picks the class; an Errno::X takes (msg, func) -- the errno is dropped
        if __scerr_fix1?(args)
          o.__send__(:initialize)
        else
          o.__send__(:initialize, *(args.size > 2 ? [args[0], args[2]] : [args[0]]))
          o.instance_variable_set(:@__errno, args[1])   # CRuby keeps the argument as given (an object with #to_int, a Float) for #errno
        end
        return o
      end
    elsif __errno_num && args.size > 2
      raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..2)"
    end
    super(*args)
  end
  def initialize(*args)
    msg = errno = loc = nil
    if !self.class.__errno_num && SystemCallError.__scerr_fix1?(args)     # SystemCallError.new(errno_number); Errno::X.new(5) is a message (TypeError)
      errno = args[0]
    elsif self.class.__errno_num
      msg, loc = args[0], args[1]                   # Errno::X.new(msg[, func]): func is any object (CRuby), not an errno
      unless msg.nil?
        msg = msg.to_str if !msg.is_a?(String) && msg.respond_to?(:to_str)
        raise TypeError, "no implicit conversion of #{args[0].class} into String" unless msg.is_a?(String)
        raise ArgumentError, "string contains null byte" if msg.encoding.ascii_compatible? && msg.include?("\0")   # StringValueCStr
      end
    else
      msg, errno, loc = args[0], args[1], args[2]
      unless msg.nil?
        msg = msg.to_str if !msg.is_a?(String) && msg.respond_to?(:to_str)
        raise TypeError, "no implicit conversion of #{args[0].class} into String" unless msg.is_a?(String)
        raise ArgumentError, "string contains null byte" if msg.encoding.ascii_compatible? && msg.include?("\0")   # StringValueCStr
      end
      errno = SystemCallError.__scerr_num(errno)
    end
    errno = Kernel.__num2int(errno) unless errno.nil? || self.class.__errno_num   # SystemCallError.new: NUM2INT (an Errno class has its own number)
    @__errno = errno || self.class.__errno_num
    base = @__errno ? __strerror(@__errno) : nil
    base = "unknown error" if base.nil? || base.empty?
    super(msg ? "#{loc.nil? ? base : "#{base} @ #{loc}"} - #{msg}" : base)   # func only goes with a message (syserr_initialize)
  end
  # The C raise path builds the exception without running #initialize, so fall
  # back to the class's own number.
  def errno
    @__errno || self.class.__errno_num
  end
  # The errno an Errno::X class (or a user subclass of one) stands for; nil for
  # SystemCallError itself.  Walks up so `Class.new(Errno::ENOENT)` inherits it.
  def self.__errno_num
    k = self
    while k && k != SystemCallError
      return k::Errno if k.const_defined?(:Errno, false)
      k = k.superclass
    end
    nil
  end
end
module Errno
  # CRuby's known_errors.def order: the first name for a number is the class (EAGAIN,
  # not EWOULDBLOCK); a name this platform lacks is NOERROR, as in CRuby
  BY_NUM__ = {}
  noerr = Class.new(SystemCallError)
  noerr.const_set(:Errno, 0)
  const_set(:NOERROR, noerr)
  BY_NUM__[0] = noerr
  __errno_table.each do |name, num|
    next if const_defined?(name, false)
    if num < 0
      const_set(name, noerr)
    elsif BY_NUM__[num]
      const_set(name, BY_NUM__[num])
    else
      cls = Class.new(SystemCallError)
      cls.const_set(:Errno, num)
      const_set(name, cls)
      BY_NUM__[num] = cls
    end
  end
  private_constant :BY_NUM__
end

# Exception-detail constructors: NameError/NoMethodError carry #name/#receiver/#args;
# KeyError/FrozenError carry #receiver (+ #key).  Stored in the same @__ ivars the
# dispatch-time raises use, so the existing C getters keep working.
class SyntaxError
  # The file the parser was reading (eval's 3rd argument), or nil.
  def path = @__path   # an exception's ivars live beside it: defined? does not see them
end
class NameError
  UNSET__ = Object.new
  def initialize(msg = nil, name = nil, receiver: UNSET__)
    super(msg)
    @__name = name
    @__lvars = __korb_caller_lvars
    unless receiver.equal?(UNSET__); @__receiver = receiver; @__has_recv = true; end
  end
  # the local variables in scope where a bare name missed (did_you_mean's
  # VariableNameChecker suggests from them); [] for any other NameError
  def local_variables = @__lvars || []
end
class NoMethodError
  def initialize(msg = nil, name = nil, args = nil, priv = false, receiver: NameError::UNSET__)
    super(msg, name, receiver: receiver)
    @__args = args
    @__priv_call = priv ? true : false
  end
  # true when the call that missed had NO explicit receiver, so a private
  # method (or a reserved word taking an argument) could have been meant.
  def private_call?
    defined?(@__priv_call) ? !!@__priv_call : false
  end
end
class KeyError
  def initialize(msg = nil, receiver: NameError::UNSET__, key: NameError::UNSET__)
    super(msg)
    unless receiver.equal?(NameError::UNSET__); @__receiver = receiver; @__has_recv = true; end
    @__key = key unless key.equal?(NameError::UNSET__)
  end
  def receiver; @__has_recv ? @__receiver : raise(ArgumentError, "no receiver is available"); end
  def key; defined?(@__key) ? @__key : raise(ArgumentError, "no key is available"); end
end
class NoMatchingPatternKeyError
  def initialize(msg = nil, matchee: NameError::UNSET__, key: NameError::UNSET__)
    super(msg)
    @__matchee = matchee unless matchee.equal?(NameError::UNSET__)
    @__key = key unless key.equal?(NameError::UNSET__)
  end
  def matchee; defined?(@__matchee) ? @__matchee : raise(ArgumentError, "no matchee is available"); end
  def key; defined?(@__key) ? @__key : raise(ArgumentError, "no key is available"); end
end
class FrozenError
  def initialize(msg = nil, receiver: NameError::UNSET__)
    super(msg)
    unless receiver.equal?(NameError::UNSET__); @__receiver = receiver; @__has_recv = true; end
  end
  def receiver; @__has_recv ? @__receiver : raise(ArgumentError, "no receiver is available"); end
end

class Object
  # `when *pats` support: the parser desugars the splat to
  # pats.__korb_when_splat(subject).  Semantics match CRuby's expansion:
  # each element is tested with #===, left to right.
  # Subject-less `case; when *pats`: each element is tested for truthiness.
  def __korb_when_splat_truthy
    ary = self
    ary = ary.to_a if !ary.is_a?(Array) && ary.respond_to?(:to_a)
    ary = [ary] unless ary.is_a?(Array)
    ary.each { |p| return true if p }
    false
  end
  private :__korb_when_splat_truthy
  def __korb_when_splat(subj)
    arr = is_a?(Array) ? self : (respond_to?(:to_a) ? to_a : [self])
    arr.any? { |pat| pat === subj }
  end
  private :__korb_when_splat
end

# LoadError#path — the feature/path that could not be loaded (the C raise sites
# stash it in @__path, like NameError#name).
class LoadError
  def path
    defined?(@__path) ? @__path : nil
  end
end

# Binding の implicit (numbered / it) parameter API — Ruby 4.0。
# koruby は _1.._9 / it を普通のローカルとして持つので、Binding からは
# ここで振り分ける: 暗黙パラメータは #local_variables には出さず、
# #implicit_parameter_get / #implicit_parameters から見せる。
class Binding
  class << self; undef_method :new; end   # made only by #binding (CRuby)
  IMPLICIT_PARAM_NAMES__ = [:it, :_1, :_2, :_3, :_4, :_5, :_6, :_7, :_8, :_9].freeze

  def self.allocate = raise(TypeError, singleton_class? ? "can't create instance of singleton class" : "allocator undefined for #{name || inspect}")

  alias_method :__lvars_all, :local_variables
  # `it` is the implicit parameter only where the table marks it so; `it = 1` makes a plain local (CRuby)
  def local_variables
    f = __it_flags
    __lvars_all.reject { |n| n == :it ? (f & 2).zero? : IMPLICIT_PARAM_NAMES__.include?(n) }
  end

  # 暗黙パラメータはスコープ厳密: 外側スコープのものは見えない
  # (#__lvars_own)。
  def implicit_parameters
    f = __it_flags
    __lvars_own.select { |n| n == :it ? (f & 1) != 0 : IMPLICIT_PARAM_NAMES__.include?(n) }.uniq.sort
  end

  def implicit_parameter_defined?(name)
    n = __implicit_param_name(name)
    n == :it ? (__it_flags & 1) != 0 : __lvars_own.include?(n)
  end

  def implicit_parameter_get(name)
    n = __implicit_param_name(name)
    unless n == :it ? (__it_flags & 1) != 0 : __lvars_own.include?(n)
      raise NameError.new("implicit parameter '#{n}' is not defined for #{inspect}", n, receiver: self)
    end
    __lvget_implicit(n)   # local_variable_get rejects _1.._9 outright
  end

  private def __implicit_param_name(name)
    n = name
    n = n.to_str if !n.is_a?(Symbol) && !n.is_a?(String) && n.respond_to?(:to_str)
    n = n.to_sym if n.is_a?(String)
    raise TypeError, "#{name.inspect} is not a symbol nor a string" unless n.is_a?(Symbol)
    raise NameError, "'#{n}' is not an implicit parameter" unless IMPLICIT_PARAM_NAMES__.include?(n)
    n
  end
end

class Binding
  # CRuby's prelude: `binding.irb` works without `require "irb"` (irb redefines it)
  def irb
    require 'irb'
    irb
  end
  alias irb irb

  # CRuby: "#<Binding:0x0000...>" (既定の Object#inspect は ivar を持たない
  # Binding では "#<Object>" になってしまう)。
  def inspect
    format("#<Binding:0x%016x>", object_id << 1)
  end
  alias_method :to_s, :inspect
  def clone = super()   # no arguments, not even freeze: (CRuby)
end

class SystemExit
  # Kernel#exit が積んだ終了ステータス (既定 0)。
  def status; defined?(@__status) ? @__status : 0; end
  def success?   # NUM2INT(status), then WIFEXITED && WEXITSTATUS == 0
    s = status
    if s > 2**31 - 1 || s < -2**31
      raise RangeError, (s.bit_length < 64 ? "integer #{s} too #{s < 0 ? 'small' : 'big'} to convert to 'int'" : "bignum too big to convert into 'long'")
    end
    (s & 0x7f) == 0 && ((s >> 8) & 0xff) == 0
  end
  def initialize(*args)
    st = args.first
    st = st.to_i if st.is_a?(Float)   # CRuby: a Float status truncates (NaN / Infinity raise FloatDomainError)
    st = st.to_int if !st.nil? && !st.is_a?(Integer) && st != true && st != false && !st.is_a?(String) && !st.is_a?(Symbol) && st.respond_to?(:to_int)   # rb_check_to_int
    if st.is_a?(Integer) || st == true || st == false
      @__status = (st == true ? 0 : st == false ? 1 : st)
      raise ArgumentError, "wrong number of arguments (given #{args.size - 1}, expected 0..1)" if args.size > 2
      super(*args[1..])
    else
      @__status = 0
      super(*args)
    end
  end
end

# An orphan `return` (Proc#call after its method returned): the C raise path
# stashes what CRuby exposes.
class LocalJumpError
  def reason = @reason.nil? && message == "no block given (yield)" ? :noreason : @reason   # CRuby tags the yield one :noreason
  def exit_value = @exit_value
end

# Kernel#throw with no matching catch: the C raise path stashes the tag/value.
class UncaughtThrowError < ArgumentError
  def initialize(*args)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 2+)" if args.size < 2
    @tag = args[0]
    @value = args[1]
    @__utfmt = args.size > 2 ? :fmt : :nil
    super(*args[2..])
  end
  def tag = @tag
  def value = @value
  # a user-built one formats its message with the tag (CRuby); the raise from #throw inspects the tag when asked
  def to_s
    case @__utfmt
    when :nil then raise TypeError, "no implicit conversion of nil into String"
    when :fmt then format(super, @tag)
    else "uncaught throw #{@tag.inspect}"
    end
  end
end

class StopIteration
  def result = @__result   # what the underlying `each` returned (external enumeration)
end
