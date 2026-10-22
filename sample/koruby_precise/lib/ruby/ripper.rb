# Ripper — CRuby では ripper.so (parse.y から生成された C 拡張) だが、koruby は
# prism 自身が持つ翻訳器 Prism::Translation::Ripper を実装に使う。prism の木を
# 歩いて Ripper のイベントを発火する Ruby 実装で、CRuby も同じものを
# prism の default gem として配っている。
#
# EXPR_* と Lexer::State は Ripper 側に置く: トークンの状態は CRuby と同じく
# Ripper::Lexer::State であってほしいので、prism の同名クラスをこれに差し替える。
class Ripper
  # lexer state のビット (CRuby の ripper.so と同じ値)
  EXPR_NONE    = 0
  EXPR_BEG     = 1 << 0
  EXPR_END     = 1 << 1
  EXPR_ENDARG  = 1 << 2
  EXPR_ENDFN   = 1 << 3
  EXPR_ARG     = 1 << 4
  EXPR_CMDARG  = 1 << 5
  EXPR_MID     = 1 << 6
  EXPR_FNAME   = 1 << 7
  EXPR_DOT     = 1 << 8
  EXPR_CLASS   = 1 << 9
  EXPR_LABEL   = 1 << 10
  EXPR_LABELED = 1 << 11
  EXPR_FITEM   = 1 << 12
  EXPR_VALUE   = EXPR_BEG
  EXPR_BEG_ANY = EXPR_BEG | EXPR_MID | EXPR_CLASS
  EXPR_ARG_ANY = EXPR_ARG | EXPR_CMDARG
  EXPR_END_ANY = EXPR_END | EXPR_ENDARG | EXPR_ENDFN

  class Lexer
    # Ripper.lex の 4 番目の要素 (CRuby の ripper/lexer.rb と同じ形)。
    # prism/lex_compat.rb は State[i] で引くので、その入口と cache も持つ。
    class State
      attr_reader :to_int, :to_s

      def initialize(i)
        @to_int = i
        @to_s = Ripper.lex_state_name(i)
        freeze
      end

      def [](index)
        case index
        when 0, :to_int then @to_int
        when 1, :to_s then @to_s
        end
      end

      alias to_i to_int
      alias inspect to_s
      def pretty_print(q) = q.text(to_s)
      def ==(i) = super || to_int == i
      def &(i) = self.class.new(to_int & i)
      def |(i) = self.class.new(to_int | i)
      def allbits?(i) = to_int.allbits?(i)
      def anybits?(i) = to_int.anybits?(i)
      def nobits?(i) = to_int.nobits?(i)

      STATES = Hash.new { |hash, key| hash[key] = new(key) }
      private_constant :STATES
      def self.[](i) = STATES[i]
    end
  end

  NAMES = {
    EXPR_BEG => "BEG", EXPR_END => "END", EXPR_ENDARG => "ENDARG",
    EXPR_ENDFN => "ENDFN", EXPR_ARG => "ARG", EXPR_CMDARG => "CMDARG",
    EXPR_MID => "MID", EXPR_FNAME => "FNAME", EXPR_DOT => "DOT",
    EXPR_CLASS => "CLASS", EXPR_LABEL => "LABEL", EXPR_LABELED => "LABELED",
    EXPR_FITEM => "FITEM",
  }.freeze
  private_constant :NAMES

  def self.lex_state_name(bits)
    return "NONE" if bits == 0
    NAMES.filter_map { |bit, name| name if bits.anybits?(bit) }.join("|")
  end
end

class Ripper
  # 実体は prism 側。定数 (EXPR_*) は上で置いたものを使う。prism は最初に使う時に
  # 読む: CRuby の ripper.so は prism に依らないので、require "ripper" だけで
  # Prism が定義されてはいけない (simplecov の unloadable_prism)。
  def self.__impl
    @__impl ||= begin
      require "prism"
      require "prism/translation/ripper"
      k = Prism::Translation::Ripper
      k::Lexer.send(:remove_const, :State)
      k::Lexer.const_set(:State, Lexer::State)
      k.prepend(SourceOrder__)
      k
    end
  end

  # The translator gives a few keywords before what precedes them in the source (`while c do ... end`'s `do`
  # and `end`, `x rescue y`'s `rescue`); a handler that counts characters as tokens come (yard) needs them in place.
  module SourceOrder__
    def visit_while_node(node)
      return super unless __loop_with_body_after?(node)
      __visit_loop(node, node.while_keyword_loc, "while") { |pr, st| on_while(pr, st) }
    end

    def visit_until_node(node)
      return __visit_loop(node, node.until_keyword_loc, "until") { |pr, st| on_until(pr, st) } if __loop_with_body_after?(node)
      statements = visit(node.statements.body.first)   # `body until cond`: the keyword after the body (super gives it first)
      bounds(node.until_keyword_loc)
      on_kw("until")
      predicate = visit(node.predicate)
      bounds(node.location)
      on_until_mod(predicate, statements)
    end

    def visit_rescue_modifier_node(node)
      expression = visit_write_value(node.expression)
      bounds(node.keyword_loc)
      on_kw("rescue")
      rescue_expression = visit(node.rescue_expression)
      bounds(node.location)
      on_rescue_mod(expression, rescue_expression)
    end

    # A string's closing token comes before the event that completes it (CRuby's lexer reads `'` before the
    # parser reduces the literal); the translator gives it after.
    private def with_string_bounds(node)
      opening = node.opening
      return super if !opening&.include?(":") && node.closing&.end_with?(":")   # `"bar": baz`: as it is
      if opening&.start_with?("<<")
        bounds(node.opening_loc)
        on_heredoc_beg(opening)
      elsif opening&.start_with?(":", "%s")
        bounds(node.opening_loc)
        on_symbeg(opening)
      elsif opening&.start_with?("`", "%x")
        bounds(node.opening_loc)
        on_backtick(opening)
      elsif opening && !opening.start_with?("?")
        bounds(node.opening_loc)
        on_tstring_beg(opening)
      end
      entry = [node, opening&.start_with?("<<")]   # a heredoc's end comes after its body, as the translator gives it
      (@__closings ||= []) << entry
      begin
        result = yield
      ensure
        @__closings.pop
      end
      entry[1] = false if opening&.start_with?("<<")
      __close_string(entry)
      result
    end

    # The event that completes a string follows `bounds(node.location)`; the closing goes just before it (a hook
    # on on_string_literal would not run when a subclass defines that handler).
    private def bounds(location)
      @__last_loc = location
      e = @__closings&.last
      if e && !e[1]
        n = e[0].location
        at_node = n.start_offset == location.start_offset && n.length == location.length
        empty_body = location.length == 0 && e[0].is_a?(Prism::SymbolNode) &&
                     e[0].closing_loc&.start_offset == location.start_offset   # `:''`
        __close_string(e) if at_node || empty_body
      end
      super
    end

    # %w() and friends: CRuby reduces an element when it reads the next one's first token (the last one after
    # the closing), so `*_new` and each `*_add` come one token late.
    WORDS__ = { "%w" => :qwords, "%i" => :qsymbols, "%W" => :words, "%I" => :symbols }.freeze

    def visit_array_node(node)
      kind = node.opening && WORDS__[node.opening[0, 2]] or return super
      opening_loc = node.opening_loc
      bounds(opening_loc)
      __send__(:"on_#{kind}_beg", node.opening)
      list = pending = previous = nil
      started = false
      flush = lambda do
        list = started ? __send__(:"on_#{kind}_add", list, pending) : __send__(:"on_#{kind}_new")
        started = true
      end
      node.elements.each do |el|
        visit_words_sep(opening_loc, previous, el)
        if kind == :qwords || kind == :qsymbols
          bounds(el.location)
          pending = on_tstring_content(el.content).tap { flush.() }
        else
          word = nil
          (el.respond_to?(:parts) ? el.parts : [el]).each_with_index do |part, i|
            literal = part.is_a?(Prism::StringNode) || part.is_a?(Prism::SymbolNode)
            if literal
              bounds(part.location)
              wp = on_tstring_content(part.content)
            end
            if i == 0
              flush.()
              word = on_word_new
            end
            wp = visit(part) unless literal
            word = on_word_add(word, wp)
          end
          pending = word
        end
        previous = el
      end
      visit_words_sep(opening_loc, node.elements.last, node.closing_loc)
      bounds(node.closing_loc)
      on_tstring_end(node.closing)
      flush.()
      bounds(node.location)
      on_array(list)
    end

    # :"a#{b}": CRuby reads the leading literal before it starts the content (a string starts it first).
    def visit_interpolated_symbol_node(node)
      first, *rest = node.parts
      return super unless first.is_a?(Prism::StringNode)
      with_string_bounds(node) do
        head = visit_string_content(first)
        bounds(first.location)
        parts = rest.inject(on_string_add(on_string_content, head)) { |c, part| on_string_add(c, visit_string_content(part)) }
        bounds(node.location)
        on_dyna_symbol(parts)
      end
    end

    # The plain cases build the content before the closing, as CRuby reduces them.
    def visit_string_node(node)
      opening = node.opening
      return super if opening.nil? || opening == "?" || opening.start_with?("<<") || node.closing&.end_with?(":")
      with_string_bounds(node) do
        bounds(node.content_loc)
        content = on_string_content
        content = on_string_add(content, on_tstring_content(node.content)) unless node.content.empty?
        __close_string(@__closings.last)
        bounds(node.location)
        on_string_literal(content)
      end
    end

    def visit_x_string_node(node)
      return super if node.opening.start_with?("<<")
      with_string_bounds(node) do
        bounds(node.content_loc)
        content = on_xstring_new
        content = on_xstring_add(content, on_tstring_content(node.content)) unless node.unescaped.empty?
        __close_string(@__closings.last)
        bounds(node.location)
        on_xstring_literal(content)
      end
    end

    private def __close_string(entry)
      return if entry[1]
      entry[1] = true
      node = entry[0]
      return unless node.closing_loc
      bounds(node.closing_loc)
      node.opening&.start_with?("<<") ? on_heredoc_end(node.closing) : on_tstring_end(node.closing)
    end

    # A constant assigned in a method is reported on the target (assign_error) and the parse goes on, as in
    # CRuby; prism counts it as an error and the translator would give only parse_error.
    def parse
      errs = error? ? result.errors : []
      return super if errs.empty?
      return __parse_recovering if errs.any? { |e| e.type != :write_target_in_method }
      @__dyn_const = errs.to_h { |e| [e.location.start_offset, e.message] }
      @__lenient = true
      begin
        super
      ensure
        @__lenient = false
      end
    end

    def error?
      @__lenient ? false : super
    end

    # CRuby's parser recovers from a syntax error and goes on dispatching the events of what it could parse
    # (ripper-tags still sees the class around an ERB tag); prism's tree is recovered too, so it is walked after
    # the parse_error events, as far as the translator can (a node it does not know ends the walk, giving nil).
    # CRuby's error recovery (`stmts: error stmt`) drops the statements up to the broken one and goes on with
    # those after it (a module body whose last statement is broken becomes empty)
    private def visit_statements_node_body(body)
      return super unless @__recovering
      last = body.rindex { |st| __has_error_node?(st) } or return super
      rest = body[(last + 1)..]
      rest.empty? ? on_stmts_add(on_stmts_new, on_void_stmt) : super(rest)
    end

    private def __has_error_node?(node)   # within this statement list (a nested one decides for itself)
      return false if node.nil? || node.is_a?(Prism::StatementsNode)
      node.is_a?(Prism::ErrorRecoveryNode) || node.compact_child_nodes.any? { |ch| __has_error_node?(ch) }
    end

    def visit_error_recovery_node(node)   # the unparsable part: nothing (CRuby skips it the same way)
      return super unless @__recovering
      bounds(node.location)
      on_void_stmt
    end

    private def __parse_recovering
      method(:parse).super_method.call   # comments, magic comments, the parse_error events
      begin
        @__recovering = true
        result.value.accept(self)          # what on_program gives, as CRuby's parse returns
      rescue StandardError, NotImplementedError
        nil
      ensure
        @__recovering = false
      end
    end

    %i[visit_constant_write_node visit_constant_operator_write_node visit_constant_and_write_node
       visit_constant_or_write_node].each do |m|
      define_method(m) do |node|
        return super(node) unless @__dyn_const&.key?(node.location.start_offset)
        bounds(node.name_loc)
        target = __assign_error(node, on_var_field(on_const(node.name.to_s)))
        if node.is_a?(Prism::ConstantWriteNode)
          bounds(node.operator_loc)
          on_op("=")
        else
          bounds(node.respond_to?(:binary_operator_loc) ? node.binary_operator_loc : node.operator_loc)
          operator = on_op(node.respond_to?(:binary_operator) ? "#{node.binary_operator}=" : node.operator_loc.slice)
        end
        value = visit_write_value(node.value)
        bounds(node.location)
        node.is_a?(Prism::ConstantWriteNode) ? on_assign(target, value) : on_opassign(target, operator, value)
      end
    end

    def visit_constant_target_node(node)
      __assign_error(node, super)
    end

    private def visit_constant_path_write_node_target(node)
      __assign_error(node, super)
    end

    private def __assign_error(node, target)
      mesg = @__dyn_const&.delete(node.location.start_offset) or return target
      bounds(node.location)
      on_assign_error(mesg, target)
    end

    private def __loop_with_body_after?(node)   # not the `body while cond` modifier
      node.statements.nil? || node.predicate.location.start_offset < node.statements.location.start_offset
    end

    private def __visit_loop(node, kw_loc, kw)
      bounds(kw_loc)
      on_kw(kw)
      predicate = visit(node.predicate)
      if node.do_keyword_loc
        bounds(node.do_keyword_loc)
        on_kw("do")
      end
      statements =
        if node.statements.nil?
          bounds(node.location)
          on_stmts_add(on_stmts_new, on_void_stmt)
        else
          visit(node.statements)
        end
      if node.end_keyword_loc
        bounds(node.end_keyword_loc)
        on_kw("end")
      end
      bounds(node.location)
      yield predicate, statements
    end
  end
  private_constant :SourceOrder__

  IMPL_CONSTS__ = %i[SexpBuilder SexpBuilderPP PARSER_EVENT_TABLE SCANNER_EVENT_TABLE PARSER_EVENTS SCANNER_EVENTS EVENTS].freeze
  private_constant :IMPL_CONSTS__
  def self.const_missing(name)
    return const_set(name, __impl.const_get(name)) if IMPL_CONSTS__.include?(name)
    super
  end

  # A subclass's own handlers (on_*, compile_error, warn, warning) run on the
  # Ripper object the user made; the translator instance forwards them there.
  FWD_EXTRA__ = %i[compile_error warn warning].freeze
  private_constant :FWD_EXTRA__

  # The translator omits some scanner events (sp, semicolon, comma, nl, ...) and gives all comments up front.
  # A subclass that handles scanner events (yard counts characters with them) gets them from Ripper.lex,
  # each just before the event that follows it in the source, as CRuby's lexer would.
  FILL__ = %i[on_sp on_semicolon on_comma on_nl on_ignored_nl on_comment
              on_embdoc_beg on_embdoc on_embdoc_end].freeze
  private_constant :FILL__
  module ScanFill__
    PATIENCE = 32   # a token the translator has not given after this many later ones never comes

    def initialize(src, filename = "(ripper)", lineno = 1)
      super
      @__sorted = __undent(Ripper.lex(src, filename, lineno))
      @__toks = __lex_order(@__sorted)
      @__at = {}
      @__toks.each_with_index { |t, i| @__at[t[0]] ||= i }
      @__done = {}
      @__ti = 0
      @__wait = 0
      @__filling = false
    end

    def self.__define_events   # on first use: naming the events loads prism, which require "ripper" must not
      return if @__defined
      @__defined = true
      Ripper.__impl::SCANNER_EVENTS.each do |ev|
      m = :"on_#{ev}"
      define_method(m) do |tok|
        return tok if FILL__.include?(m) && !@__filling   # the translator's own: given in its place below
        return super(tok) if @__filling
        k = @__at[[@lineno, @column]]
        return tok if k && @__early&.delete(k)   # given already, before the clause it closes
        __settle(k)
        r = super(tok)
        @__done[k] = true if k
        @__wait += 1 if k.nil? || k > @__ti
        r
      end
      private m
      end
    end

    def on_program(*a)
      __settle(nil, true)
      super
    end
    private :on_program

    # CRuby reduces a body or a rescue / ensure clause on reading the keyword after it (`end`, `else`,
    # `ensure`), so that keyword comes first (yard's rescue source ends with `end`) and lineno is at it.
    %i[on_rescue on_ensure on_bodystmt].each do |m|
      define_method(m) do |*a|
        __early_kw
        super(*a)
      end
      private m
    end

    private def __early_kw
      i = @__ti
      i += 1 while (t = @__toks[i]) && (@__done[i] || FILL__.include?(t[1]) || t[4] == :fill)
      return unless t && t[1] == :on_kw && %w[end else ensure].include?(t[2])
      sl, sc = @lineno, @column
      @lineno, @column = t[0]
      begin
        on_kw(t[2])
      ensure
        @lineno, @column = sl, sc
      end
      (@__early ||= {})[i] = true
      src = result.source
      off = src.offsets[t[0][0] - src.start_line] + t[0][1]
      @__last_loc = Prism::Location.new(src, off, t[2].bytesize)
    end

    # A <<~ body line is one tstring_content to the parser; Ripper::Lexer splits its indent off as ignored_sp.
    private def __undent(toks)
      out = []
      toks.each do |t|
        pr = out.last
        if pr && pr[1] == :on_ignored_sp && t[1] == :on_tstring_content && pr[0][0] == t[0][0]
          out[-1] = [pr[0], :on_tstring_content, pr[2] + t[2], t[3]]
        else
          out[-1] = [pr[0], :on_tstring_content, pr[2], pr[3], :fill] if pr && pr[1] == :on_ignored_sp   # before `#{`: the translator omits it
          out << t
        end
      end
      out
    end

    # Ripper.lex is sorted by position; CRuby's lexer reads a heredoc's body right after its opener and then
    # comes back for the rest of that line.
    private def __lex_order(sorted)
      toks = sorted.dup
      out = []
      i = 0
      while i < toks.size
        t = toks[i]
        out << t
        i += 1
        next unless t[1] == :on_heredoc_beg
        line = t[0][0]
        rest = []
        rest << toks.delete_at(i) while i < toks.size && toks[i][0][0] == line
        while i < toks.size
          b = toks[i]
          out << b
          i += 1
          break if b[1] == :on_heredoc_end
        end
        toks.insert(i, *rest)
      end
      out
    end

    # Give the omitted tokens that come before token `k` (the one about to be dispatched), as far as every
    # token before them has been dispatched: the translator gives some out of order (a loop's `end` first).
    private def __settle(k, all = false)
      while (t = @__toks[@__ti])
        if FILL__.include?(t[1]) || t[4] == :fill
          __fill_nl_or_one(t)
          next
        end
        break if !all && @__ti == k
        unless @__done[@__ti] || all || @__wait >= PATIENCE
          break
        end
        @__ti += 1
        @__wait = 0
      end
    end

    private def __fill_nl_or_one(t)
      @__ti += 1
      if t[1] == :on_nl                # CRuby reads the comment lines after a newline (a leading `.`?) before it
        j = @__ti
        loop do
          k = j
          k += 1 if @__toks[k]&.[](1) == :on_sp
          break unless @__toks[k]&.[](1) == :on_comment
          j = k + 1
        end
        (@__ti...j).each { |i| __fill_one(@__toks[i]) }
        @__ti = j
      end
      __fill_one(t)
    end

    private def __fill_one(t)
      sl, sc = @lineno, @column
      @lineno, @column = t[0]
      @__filling = true
      begin
        __send__(t[1], t[2])
      ensure
        @__filling = false
        @lineno, @column = sl, sc
      end
    end
  end
  private_constant :ScanFill__
  def self.__impl_for(klass)
    (@__impl_for ||= {})[klass] ||= begin
      names = (klass.instance_methods + klass.private_instance_methods).uniq.select do |n|
        (n.start_with?("on_") || FWD_EXTRA__.include?(n)) &&
          !(Ripper <= klass.instance_method(n).owner)   # the user's, not Ripper's or above
      end
      if names.empty?
        __impl
      else
        scan = names.any? { |n| __impl::SCANNER_EVENTS.include?(n.to_s.delete_prefix("on_").to_sym) }
        parser = __impl::PARSER_EVENTS.to_h { |e| [:"on_#{e}", true] }
        Class.new(__impl) do
          names.each do |n|
            if parser[n]
              # CRuby reduces after reading the node's last token, so lineno/column are at its end
              define_method(n) do |*a, &b|
                l = @__last_loc or return @__outer.__send__(n, *a, &b)
                sl, sc = @lineno, @column
                @lineno, @column = l.end_line, l.end_column
                begin
                  @__outer.__send__(n, *a, &b)
                ensure
                  @lineno, @column = sl, sc
                end
              end
            else
              define_method(n) { |*a, &b| @__outer.__send__(n, *a, &b) }
            end
          end
          if scan
            ScanFill__.__define_events
            prepend ScanFill__
          end
        end
      end
    end
  end

  class << self
    # CRuby の ripper.so は StringValue() でソースを取るので String そのもので
    # なくてもよい (rspec は EncodedString、IO を渡す使い方もある)。prism の
    # 翻訳器は String のメソッドを直に呼ぶので、ここで実体に均しておく。
    def __source(src)
      return src if src.is_a?(String)
      String.try_convert(src) || (src.respond_to?(:read) ? src.read : src.to_s)
    end

    def parse(src, filename = "(ripper)", lineno = 1) = __impl.parse(__source(src), filename, lineno)
    def lex(src, filename = "-", lineno = 1, raise_errors: false)
      __impl.lex(__source(src), filename, lineno, raise_errors: raise_errors)
    end
    def tokenize(src, filename = "-", lineno = 1, raise_errors: false)
      lex(src, filename, lineno, raise_errors: raise_errors).map { |_, _, token, _| token }
    end
    def sexp(src, filename = "-", lineno = 1, raise_errors: false) =
      __impl.sexp(__source(src), filename, lineno, raise_errors: raise_errors)
    def sexp_raw(src, filename = "-", lineno = 1, raise_errors: false) =
      __impl.sexp_raw(__source(src), filename, lineno, raise_errors: raise_errors)
    # Ripper.slice は TokenPattern (ripper/lexer.rb) が要る。prism の翻訳器には
    # 無いので未実装 — 黙って nil を返すと「一致しなかった」と読めてしまう。
    def slice(src, pattern, n = 0)
      raise NotImplementedError, "Ripper.slice is not implemented on koruby"
    end
  end

  def initialize(src, filename = "(ripper)", lineno = 1)
    @impl = Ripper.__impl_for(self.class).new(Ripper.__source(src), filename, lineno)
    @impl.instance_variable_set(:@__outer, self)
  end

  # the default handlers (CRuby's _dispatch_N): a scanner / parser event gives
  # back its first argument, so a subclass's `super` works
  def method_missing(name, *args, &blk)
    return args[0] if name.start_with?("on_") && Ripper.__impl.private_method_defined?(name)
    return nil if FWD_EXTRA__.include?(name)
    super
  end
  def respond_to_missing?(name, priv = false)   # private in CRuby's Ripper too
    (priv && name.start_with?("on_") && Ripper.__impl.private_method_defined?(name)) || super
  end

  def parse = (@parsed = true; @impl.parse)
  def error? = @impl.error?
  def filename = @impl.filename
  def lineno = @impl.lineno
  def column = @impl.column
  def state = @impl.state
  # what the parser has seen so far (the source's own encoding before #parse)
  def encoding = @parsed ? @impl.encoding : @impl.__send__(:source).encoding
  def end_seen? = @parsed ? @impl.end_seen? : false
  attr_accessor :yydebug, :debug_output                # no parser trace to give
end

# ripper/filter.rb: walk the token stream Ripper.lex gives, calling #on_<event>
# (or #on_default) with each token and the running data
class Ripper
  class Filter
    def initialize(src, filename = "-", lineno = 1)
      @__src = src
      @__filename = filename
      @__lineno = lineno
      @__line = nil
      @__col = nil
      @__state = nil
    end

    def filename = @__filename
    def lineno = @__line
    def column = @__col
    def state = @__state

    def parse(init = nil)
      data = init
      Ripper.lex(@__src, @__filename, @__lineno).each do |pos, event, tok, state|
        @__line, @__col = *pos
        @__state = state
        data = if respond_to?(event, true)
                 __send__(event, tok, data)
               else
                 on_default(event, tok, data)
               end
      end
      data
    end

    private

    def on_default(event, token, data) = data
  end
end
