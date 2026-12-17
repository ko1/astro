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
      require File.join(__dir__, "prism")   # koruby's own: a `prism` earlier on $LOAD_PATH (simplecov's unloadable stub) is the program's
      require "prism/translation/ripper"
      k = Prism::Translation::Ripper
      k::Lexer.send(:remove_const, :State)
      k::Lexer.const_set(:State, Lexer::State)
      k.prepend(SourceOrder__)
      Prism.const_get(:LexCompat, false).const_get(:Heredoc, false).const_get(:DedentingHeredoc, false).prepend(DedentLine__)
      k
    end
  end

  # A `#{` right after a "\n" content token (the end of a line that has an interpolation) starts a line with
  # no indent; lex_compat only knew a line had ended after a content token it measured.
  module DedentLine__
    def initialize
      super
      @ended_on_newline = true   # the body's first line starts a line too
    end

    def to_a
      @dedent ||= 2147483647     # only blank lines: CRuby's INT_MAX takes all their leading whitespace
      super
    end

    def <<(token)
      super
      @ended_on_newline = true if token[1] == :on_tstring_content && embexpr_balance == 0 && token[2].end_with?("\n")
    end
  end
  private_constant :DedentLine__

  # The parse result as the translator's #parse sees it: no __END__ (visit_program_node gives it last, as
  # CRuby's lexer reaches it) and the errors as CRuby's parser reports them (SourceOrder__#__ripper_errors).
  class ParseView__
    def initialize(r, errors) = (@r = r; @errors = errors)
    def data_loc = nil
    attr_reader :errors
    def method_missing(m, *a, **kw, &b) = @r.__send__(m, *a, **kw, &b)
    def respond_to_missing?(m, priv = false) = @r.respond_to?(m, priv)
  end
  private_constant :ParseView__
  ErrorView__ = Struct.new(:type, :location, :message, :level)
  private_constant :ErrorView__
  # a lexer error CRuby gives to #compile_error, not #on_parse_error
  class CompileErrorMessage__ < String; end
  private_constant :CompileErrorMessage__

  # The translator gives a few keywords before what precedes them in the source (`while c do ... end`'s `do`
  # and `end`, `x rescue y`'s `rescue`); a handler that counts characters as tokens come (yard) needs them in place.
  # A position past a newline that CRuby still counts on its line (it has read the "\n" but not the next line)
  LineEnd__ = Struct.new(:start_offset, :end_offset, :end_line, :end_column) do
    def length = end_offset - start_offset
    def slice = ""
  end
  private_constant :LineEnd__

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

    # <<~: CRuby's indent is each non-blank line's leading whitespace, so a line that starts with `#{` has none
    # (the translator only measured string parts).  Prism drops the whitespace before a `#{` when the dedent
    # empties it; CRuby's lexer still gives it as a tstring_content that on_heredoc_dedent empties.
    private def visit_heredoc_node_whitespace(parts)
      ws = nil
      __heredoc_each_part(parts) do |part, at_start|
        next unless at_start
        line = __heredoc_line(part.location)
        next if line.strip.empty?
        w = 0
        line.each_char { |ch| break unless ch == " " || ch == "\t"; w = ch == "\t" ? (w / 8 + 1) * 8 : w + 1 }
        ws = ws ? [ws, w].min : w
      end
      ws || NO_INDENT__   # only blank lines: CRuby's width stays INT_MAX
    end

    # CRuby's dedent takes only spaces and tabs (the translator's took a "\n" too, emptying a line's end)
    def dedent_string(string, width)
      col = 0
      i = 0
      while i < string.bytesize && col < width
        ch = string.getbyte(i)
        if ch == 0x20 then col += 1
        elsif ch == 0x09 then (n = (col / 8 + 1) * 8) > width ? break : col = n
        else break
        end
        i += 1
      end
      string.replace(string.byteslice(i..))
      i
    end

    private def visit_heredoc_node(parts, base, &blk)
      common = visit_heredoc_node_whitespace(parts)
      return __visit_heredoc_undented(parts, base, &blk) if common == 0
      @__closings&.last&.[]=(2, :dedent)   # its end comes after the last add, before heredoc_dedent
      bounds(parts.first.location)
      src = result.source
      acc = base
      __heredoc_each_part(parts) do |part, at_start|
        loc = part.location
        if at_start && !part.is_a?(Prism::StringNode) && loc.start_column > 0
          ws = Prism::Location.new(src, loc.start_offset - loc.start_column, loc.start_column)
          bounds(ws)
          acc = yield acc, on_tstring_content(ws.slice)
        end
        acc = yield acc, visit_string_content(part)
      end
      (e = @__closings&.last) && e[1] == :heredoc_body && __close_string(e)   # CRuby: heredoc_end, then heredoc_dedent
      bounds(parts.first.location)
      on_heredoc_dedent(acc, common)
    end

    # the translator's width-0 case (adjacent string parts are one tstring_content), with the end before the last add
    private def __visit_heredoc_undented(parts, base)
      acc = base
      run = []
      flush = lambda do |last|
        bounds(run[0].location)
        tc = on_tstring_content(run.map(&:content).join)
        (e = @__closings&.last) && e[1] == :heredoc_body && __close_string(e) if last
        acc = yield acc, tc
        run = []
      end
      bounds(parts.first.location)
      parts.each do |part|
        if part.is_a?(Prism::StringNode)
          run << part
        else
          flush.(false) unless run.empty?
          acc = yield acc, visit(part)
        end
      end
      flush.(true) unless run.empty?
      acc
    end

    # A heredoc that is not dedented: CRuby reads its end before reducing the last content
    private def visit_string_content(part)
      r = super
      e = @__closings&.last
      if e && e[1] == :heredoc_body && !e[2] && part.is_a?(Prism::StringNode)
        n = e[0]
        last = n.respond_to?(:content_loc) ? n.content_loc.end_offset : n.parts.last.location.end_offset
        __close_string(e) if part.location.end_offset == last
      end
      r
    end

    private def __heredoc_each_part(parts)
      at_start = true
      parts.each do |part|
        yield part, at_start
        at_start = part.is_a?(Prism::StringNode) && part.location.slice.end_with?("\n")
      end
    end

    private def __heredoc_line(loc)
      bol = loc.start_offset - loc.start_column
      text = result.source.source
      eol = text.byteindex("\n", bol) || text.bytesize
      text.byteslice(bol, eol - bol)
    end

    # `not ()` (a space before the parens) is `not` of an empty parenthesized expression; only `not()` is bare
    def visit_call_node(node)
      rc = node.receiver
      return __visit_call_do_block(node) if __call_do_block?(node)
      return __visit_colon_const_brace(node) if __colon_const_brace?(node)
      return super unless node.name == :! && node.message == "not" && node.opening_loc.nil? &&
                          rc.is_a?(Prism::ParenthesesNode) && rc.body.nil? &&
                          rc.opening_loc.start_offset > node.message_loc.end_offset
      bounds(node.message_loc)
      on_kw("not")
      receiver = visit(rc)
      bounds(node.location)
      on_unary(:not, receiver)
    end

    # `a::C {}`: parse.y reduces a `::` call of a constant name with a brace block and no arguments as a
    # command_call with nil arguments (primary_value tCOLON2 tCONSTANT brace_block)
    private def __colon_const_brace?(node)
      node.call_operator == "::" && node.opening_loc.nil? && node.arguments.nil? &&
        node.block.is_a?(Prism::BlockNode) && node.block.opening == "{" && node.message&.match?(/\A[A-Z]/)
    end

    private def __visit_colon_const_brace(node)
      receiver = visit(node.receiver)
      bounds(node.call_operator_loc)
      call_operator = visit_call_operator(node.call_operator)
      bounds(node.message_loc)
      message = visit_token(node.message, false)
      bounds(node.block.opening_loc)
      call = on_command_call(receiver, call_operator, message, nil)
      block = visit(node.block)
      bounds(node.block.location)
      on_method_add_block(call, block)
    end

    # `m args do ... end` / `r.m(args) do ... end`: the forms below are the translator's, with the call's event
    # moved before the block's (the translator gives the block first)
    private def __call_do_block?(node)
      b = node.block
      return false unless b.is_a?(Prism::BlockNode) && b.opening == "do" && node.name != :[] && node.name != :[]=
      return false if node.call_operator_loc.nil? && (node.receiver || node.variable_call?)   # a binary / unary operator
      return false if node.equal_loc || (node.name.end_with?("=") && !node.message.end_with?("="))
      !(node.call_operator_loc.nil? && node.opening_loc.nil? && node.arguments.nil?)   # `loop do`: the block comes first
    end

    private def __visit_call_do_block(node)
      if node.call_operator_loc
        receiver = visit(node.receiver)
        bounds(node.call_operator_loc)
        call_operator = visit_call_operator(node.call_operator)
        message = node.message_loc.nil? ? :call : (bounds(node.message_loc); visit_token(node.message, false))
      else
        bounds(node.message_loc)
        message = visit_token(node.message, false)
      end
      if node.opening_loc
        bounds(node.opening_loc)
        on_lparen("(")
      end
      arguments, block_node = visit_call_node_arguments(node.arguments, node.block,
                                                        trailing_comma?(node.arguments&.location || node.location, node.closing_loc || node.location))
      if node.closing_loc
        bounds(node.closing_loc)
        on_rparen(")")
      end
      at = node.closing_loc || node.block.opening_loc   # where CRuby stands when it reduces the call
      call =
        if node.call_operator_loc.nil?
          bounds(at)
          if node.opening_loc.nil?
            on_command(message, arguments)
          else
            paren = on_arg_paren(arguments)
            on_method_add_arg(on_fcall(message), paren)
          end
        elsif node.opening_loc.nil?
          bounds(at)
          node.arguments.nil? ? on_call(receiver, call_operator, message) : on_command_call(receiver, call_operator, message, arguments)
        else
          bounds(at)
          arguments = on_arg_paren(arguments)
          on_method_add_arg(on_call(receiver, call_operator, message), arguments)
        end
      block = visit(block_node)
      bounds(node.block.location)
      on_method_add_block(call, block)
    end

    # A string's closing token comes before the event that completes it (CRuby's lexer reads `'` before the
    # parser reduces the literal); the translator gives it after.
    private def with_string_bounds(node)
      opening = node.opening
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
      entry = [node, opening&.start_with?("<<") ? :heredoc : false]   # a heredoc's end: after its body, before the literal
      (@__closings ||= []) << entry
      begin
        result = yield
      ensure
        @__closings.pop
      end
      __close_string(entry)
      result
    end

    # The event that completes a string follows `bounds(node.location)`; the closing goes just before it (a hook
    # on on_string_literal would not run when a subclass defines that handler).
    private def bounds(location)
      @__last_loc = location
      if @__reduce_at && (r = @__reduce_at[[location.start_offset, location.length]]) && (r[0] -= 1) == 0
        @__reduce_at.delete([location.start_offset, location.length])
        super
        return @__last_loc = r[1]
      end
      e = @__closings&.last
      if e && e[1] != true
        n = e[0].location
        at_node = n.start_offset == location.start_offset && n.length == location.length
        empty_body = location.length == 0 && e[0].is_a?(Prism::SymbolNode) &&
                     e[0].closing_loc&.start_offset == location.start_offset   # `:''`
        if e[1] == :heredoc                # its end: at the literal's event once the body has been given
          e[1] = :heredoc_body if location.start_offset >= n.end_offset
        elsif e[1] == :heredoc_body ? at_node : (at_node || empty_body)
          __close_string(e)
        end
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

    # The plain cases (and a heredoc without `#{`) build the content before the closing, as CRuby reduces them.
    # An empty <<~ is dedented too, by CRuby's "no indent seen" width.
    def visit_string_node(node)
      opening = node.opening
      return super if opening.nil? || opening == "?" || node.closing&.end_with?(":") ||
                      (opening.start_with?("<<~") && !node.content.empty?)
      with_string_bounds(node) do
        bounds(node.content_loc)
        content = on_string_content
        unless node.content.empty?
          tc = on_tstring_content(node.content)
          __close_string(@__closings.last) if opening.start_with?("<<")   # CRuby reads a heredoc's end before the add
          content = on_string_add(content, tc)
        end
        __close_string(@__closings.last)
        bounds(node.location)
        content = on_heredoc_dedent(content, NO_INDENT__) if opening.start_with?("<<~")
        on_string_literal(content)
      end
    end

    def visit_x_string_node(node)
      opening = node.opening
      return super if opening.start_with?("<<~") && !node.content.empty?
      with_string_bounds(node) do
        bounds(node.content_loc)
        content = on_xstring_new
        unless node.content.empty?
          tc = on_tstring_content(node.content)
          __close_string(@__closings.last) if opening.start_with?("<<")
          content = on_xstring_add(content, tc)
        end
        __close_string(@__closings.last)
        bounds(node.location)
        content = on_heredoc_dedent(content, NO_INDENT__) if opening.start_with?("<<~")
        on_xstring_literal(content)
      end
    end
    NO_INDENT__ = 2147483647   # parse.y's heredoc_indent before a line has set it (INT_MAX)

    private def __close_string(entry)
      return if entry[1] == true
      entry[1] = true
      node = entry[0]
      return unless node.closing_loc
      bounds(node.closing_loc)
      if node.opening&.start_with?("<<") then on_heredoc_end(node.closing)
      elsif !node.opening&.include?(":") && node.closing.end_with?(":")   # `"bar": baz`: before the symbol's event
        on_label_end(node.closing) unless node.closing == ":"
      else on_tstring_end(node.closing)
      end
    end

    # A constant assigned in a method is reported on the target (assign_error) and the parse goes on, as in
    # CRuby; prism counts it as an error and the translator would give only parse_error.
    def parse
      raw = result
      @__data_loc = raw.data_loc
      @__view = ParseView__.new(raw, __ripper_errors(raw))
      begin
        __parse_lenient(raw.errors) { super }
      ensure
        @__view = nil
      end
    end

    def initialize(source, filename = "(ripper)", lineno = 1) = (@__line0 = lineno; super)
    # the translator's own parse starts at line 1
    def result = @__view || (@result ||= Prism.parse(source, partial_script: true, version: "current", freeze: true,
                                                     encoding: source.encoding, line: @__line0 || 1))

    # parse.y's wording of an error prism words differently
    PARSE_Y_MESSAGE__ = {
      "invalid method name; a setter method cannot be defined in an endless method definition" => "setter method cannot be defined in an endless method definition",
    }.freeze
    UNTERMINATED__ = {
      string_literal_eof: "unterminated string meets end of file", string_literal_term: "unterminated string meets end of file",
      string_interpolated_term: "unterminated string meets end of file", xstring_term: "unterminated string meets end of file",
      symbol_term_dynamic: "unterminated string meets end of file", symbol_term_interpolated: "unterminated string meets end of file",
      regexp_term: "unterminated regexp meets end of file", list_i_lower_term: "unterminated list meets end of file",
      list_i_upper_term: "unterminated list meets end of file", list_w_lower_term: "unterminated list meets end of file",
      list_w_upper_term: "unterminated list meets end of file", embdoc_term: "embedded document meets end of file",
    }.freeze
    BISON_TOKEN__ = { "integer" => "integer literal", "float" => "float literal", "rational" => "rational literal",
                      "imaginary" => "imaginary literal" }.freeze

    # CRuby's parser stops at the first syntax error ("syntax error, unexpected X[, expecting 'Y']"), and an
    # unterminated literal is the lexer's compile_error alone, at the start of the body it was reading.
    private def __ripper_errors(raw)
      errs = raw.errors
      return errs if errs.empty?
      if (u = errs.find { |e| UNTERMINATED__.key?(e.type) || e.type == :heredoc_term })
        msg = UNTERMINATED__[u.type] || u.message.sub(/\Aunterminated heredoc; /, "")
        return [ErrorView__.new(:compile_error, __unterminated_loc(raw) || u.location, CompileErrorMessage__.new(msg), u.level)]
      end
      out = []
      syntax = nil
      errs.each do |e|
        m = e.message
        if m.start_with?("unexpected ")
          syntax ||= e
        elsif !m.start_with?("expected ")
          pm = PARSE_Y_MESSAGE__[m]
          out << (pm ? ErrorView__.new(e.type, e.location, pm, e.level) : e)
        end
      end
      syntax ||= errs.find { |e| e.message.start_with?("expected ") }
      return out unless syntax
      m = syntax.message
      if (md = /\Aunexpected (.+?)(?:([;,]) (.*))?\z/m.match(m))
        tok, rest = md[1], md[3].to_s
        tok = BISON_TOKEN__.fetch(tok, tok)
        exp = if (c = rest[/\Aexpected an? `([)\]}])` to close/, 1]) then ", expecting '#{c}'"
              elsif rest.start_with?("expecting ") then ", #{rest}"
              elsif tok == "end-of-input" && (c = __unclosed_at_eof(syntax, errs)) then ", expecting '#{c}'"
              elsif tok == "end-of-input" && __open_body?(raw, errs) then ", expecting 'end' or dummy end"
              end
        m = "syntax error, unexpected #{tok}#{exp}"
      elsif syntax.type == :hash_term && errs.size == 1   # `{a: 1` and nothing after it
        m = "syntax error, unexpected end-of-input, expecting '}'"
      elsif syntax.type == :expect_rparen && errs.size == 1   # a bare `(`: bison expects too much to name one
        m = "syntax error, unexpected end-of-input"
      end
      [ErrorView__.new(syntax.type, syntax.location, m, syntax.level), *out]
    end

    # the closer bison expects at end of input: an unclosed `(` / `[` after something was read in it
    private def __unclosed_at_eof(syntax, errs)
      return unless syntax.type == :unexpected_token_close_context || syntax.type == :array_separator
      errs.each do |e|
        next if e.equal?(syntax)
        c = e.message[/\Aexpected a matching `([)\]}])`/, 1] || e.message[/expected an? `([)\]}])` to close/, 1]
        return c if c
      end
      nil
    end

    # a construct left without its `end` that has a statement in it (bison then expects the `end`)
    private def __open_body?(raw, errs)
      e = errs.find { |x| x.message.match?(/\Aexpected an `end` to close|to end with `end`\z/) } or return false
      text = raw.source.source
      l = e.location
      rest = if l.slice == "do" || l.slice == "{"
               text.byteslice(l.end_offset..).sub(/\A\s*\|[^|]*\|/, "")
             else
               (nl = text.byteindex("\n", l.start_offset)) ? text.byteslice((nl + 1)..) : ""
             end
      rest.match?(/\S/)
    end

    # where CRuby's lexer was when it hit the end: the body of the literal left open (its last line), or a
    # heredoc's identifier
    private def __unterminated_loc(raw)
      open = nil
      walk = lambda do |n|
        return unless n
        if n.respond_to?(:opening_loc) && n.respond_to?(:closing_loc) && n.opening_loc &&
           (n.closing_loc.nil? || n.closing_loc.length == 0)
          open = n if open.nil? || n.opening_loc.start_offset >= open.opening_loc.start_offset
        end
        n.compact_child_nodes.each(&walk)
      end
      walk.(raw.value)
      return unless open
      src = raw.source
      ol = open.opening_loc
      off = if (h = ol.slice[/\A<<[~-]?/]) then ol.start_offset + h.bytesize
            else
              body = ol.end_offset
              nl = src.source.byterindex("\n", src.source.bytesize - 1)
              nl && nl >= body && nl + 1 < src.source.bytesize ? nl + 1 : body
            end
      Prism::Location.new(src, off, 0)
    end

    # the translator gives every error that has no event of its own to on_parse_error
    def on_parse_error(msg)
      msg.is_a?(CompileErrorMessage__) ? compile_error(String.new(msg)) : super
    end

    # `a, = b` / `for a, in b`: CRuby 4.1 gives no excessed_comma for a target list (a block's `|a,|` has one)
    private def visit_multi_target_node_targets(lefts, rest, rights, skippable)
      rest.is_a?(Prism::ImplicitRestNode) ? super(lefts, nil, rights, skippable) : super
    end

    private def __parse_lenient(raw_errors)
      errs = error? ? raw_errors : []
      return yield if errs.empty?
      return __parse_recovering if errs.any? { |e| e.type != :write_target_in_method }
      @__dyn_const = errs.to_h { |e| [e.location.start_offset, e.message] }
      @__lenient = true
      begin
        yield
      ensure
        @__lenient = false
      end
    end

    def visit_program_node(node)
      return super unless (dl = @__data_loc)
      statements = visit_statements_node_body(node.statements)
      bounds(dl)
      on___end__(dl.slice.each_line.first)
      bounds(node.location)
      on_program(statements)
    end

    def error?
      @__lenient ? false : super
    end

    # CRuby's parser recovers from a syntax error and goes on dispatching the events of what it could parse
    # (ripper-tags still sees the class around an ERB tag); prism's tree is recovered too, so it is walked after
    # the parse_error events, as far as the translator can (a node it does not know ends the walk, giving nil).
    # CRuby's error recovery (`stmts: error stmt`) drops the statements up to the broken one and goes on with
    # those after it (a module body whose last statement is broken becomes empty)
    private def visit_statements_node_body(node, class_name_loc = nil)
      return super unless node && @__recovering && !@__eof_at   # at the end of the input nothing after it is dropped
      body = node.body
      last = body.rindex { |st| __has_error_node?(st) } or return super
      rest = body[(last + 1)..]
      rest.empty? ? on_stmts_add(on_stmts_new, on_void_stmt) : super(node.copy(body: rest), class_name_loc)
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

    # At the end of the input bison reduces what it read before it reports the error (`render x do`'s command, the
    # block, with a dummy end) but never what is still open (a `class` or a `def`): the recovered tree is walked first,
    # with the events of an open node reaching the error left out (__eof_mute?), and the parse_error comes after.
    private def __parse_recovering
      eof = result.errors.find { |e| e.message.start_with?("syntax error, unexpected end-of-input") }
      return __walk_recovered(nil) unless eof
      @__eof_at = true
      __note_open_nodes(result.value)
      begin
        __walk_recovered(true)
      ensure
        @__eof_at = nil
      end
      method(:parse).super_method.call   # comments, magic comments, the parse_error events
    end

    private def __walk_recovered(eof)
      method(:parse).super_method.call unless eof   # mid-input: the parse_error events come first
      begin
        @__recovering = true
        result.value.accept(self)          # what on_program gives, as CRuby's parse returns
      rescue StandardError, NotImplementedError => e
        raise if e.equal?(@__user_exc)         # a handler's own (syntax_tree raises its ParseError), not the walk's
        nil
      ensure
        @__recovering = false
      end
    end

    EOF_MUTE__ = %i[on_class on_module on_sclass on_def on_defs on_if on_unless on_while on_until on_case on_begin
                    on_for on_array on_hash on_paren on_lambda on_do_block on_brace_block].to_h { [_1, true] }.freeze
    EOF_CALL__ = %i[on_fcall on_call on_command_call on_method_add_arg on_arg_paren].to_h { [_1, true] }.freeze
    def __eof_mute?(n, l)
      return false unless @__eof_at && l
      return true if n == :on_program
      k = [l.start_offset, l.end_offset]
      (EOF_MUTE__[n] && @__open[k]) || (EOF_CALL__[n] && @__open_call[k]) || (n == :on_method_add_block && @__open_blk[k])
    end

    # the nodes whose closing token prism had to make up (zero length) or found missing
    private def __note_open_nodes(root)
      @__open = {}; @__open_call = {}; @__open_blk = {}
      st = [root]
      while (nd = st.pop)
        k = [nd.location.start_offset, nd.location.end_offset]
        case nd
        when Prism::CallNode
          @__open_call[k] = true if nd.opening_loc && __open_loc?(nd.closing_loc, true)
          if nd.block.is_a?(Prism::BlockNode) && __open_loc?(nd.block.closing_loc)   # bounds: the call or the block
            bk = [nd.block.location.start_offset, nd.block.location.end_offset]
            @__open_blk[k] = @__open_blk[bk] = true
            b = nd.block.body                          # nothing read in it: bison has no block to reduce before the error
            @__open[bk] = true if b.nil? || (b.is_a?(Prism::StatementsNode) && b.body.all?(Prism::ErrorRecoveryNode))
          end
        when Prism::BlockNode   # with its call above
        when Prism::BeginNode
          @__open[k] = true if nd.begin_keyword_loc && __open_loc?(nd.end_keyword_loc, true)
        when Prism::IfNode, Prism::UnlessNode, Prism::WhileNode, Prism::UntilNode
          kw = nd.respond_to?(:if_keyword_loc) ? nd.if_keyword_loc : nd.keyword_loc
          @__open[k] = true if kw && kw.slice != "elsif" && kw.start_offset <= nd.predicate.location.start_offset &&
                               __open_loc?(nd.end_keyword_loc, true)
        else
          @__open[k] = true if (nd.respond_to?(:end_keyword_loc) && __open_loc?(nd.end_keyword_loc)) ||
                               (nd.respond_to?(:closing_loc) && nd.respond_to?(:opening_loc) && nd.opening_loc &&
                                __open_loc?(nd.closing_loc, true))
        end
        st.concat(nd.compact_child_nodes)
      end
    end
    private def __open_loc?(l, nil_open = false) = l.nil? ? nil_open : l.length == 0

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

    # `def m` with no parentheses: CRuby reduces the empty params on reading the token after the name
    def visit_def_node(node)
      if node.parameters.nil? && node.lparen_loc.nil? && (la = __lookahead_after(node.name_loc.end_offset))
        __reduce_at(node.location, 1, la)
      end
      super
    end

    # CRuby reduces a whole rescue chain on reading the keyword after its last clause (`end` / `else` / `ensure`)
    def visit_rescue_node(node)
      if (kw = __keyword_after(node.location.end_offset))
        n = 1 + (node.exceptions.length > 1 ? 1 : 0) + (node.statements.nil? ? 1 : 0)   # the last bounds(node.location)
        __reduce_at(node.location, n, kw)
      end
      super
    end

    private def __reduce_at(loc, nth, at) = ((@__reduce_at ||= {})[[loc.start_offset, loc.length]] = [nth, at])

    private def __lookahead_after(i)
      src = result.source
      str = src.source
      i += 1 while (ch = str.getbyte(i)) == 32 || ch == 9
      case ch
      when 10 then LineEnd__.new(i, i + 1, src.line(i), src.column(i) + 1)
      when 35
        j = str.byteindex("\n", i) or return Prism::Location.new(src, i, str.bytesize - i)
        LineEnd__.new(i, j + 1, src.line(j), src.column(j) + 1)
      when 59, 61 then Prism::Location.new(src, i, 1)   # `;` `=`
      end
    end

    private def __keyword_after(i)
      src = result.source
      str = src.source
      loop do
        ch = str.getbyte(i)
        if ch == 32 || ch == 9 || ch == 10 || ch == 13 || ch == 59 then i += 1
        elsif ch == 35 then i = str.byteindex("\n", i) || str.bytesize
        else break
        end
      end
      w = str.byteslice(i, 6)[/\A(?:end|else|ensure)\b/] or return nil
      Prism::Location.new(src, i, w.bytesize)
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

    # `a, = b`: CRuby reads the trailing comma before it reduces excessed_comma (syntax_tree consumes it there)
    def on_excessed_comma(*a)
      if (k = @__at[[@lineno, @column]])
        __settle(k)
        t = @__toks[@__ti]
        __fill_nl_or_one(t) if @__ti == k && t[1] == :on_comma
      end
      super
    end
    private :on_excessed_comma

    # CRuby reduces a body or a rescue / ensure clause on reading the keyword after it (`end`, `else`,
    # `ensure`), so that keyword comes first (yard's rescue source ends with `end`) and lineno is at it.
    # `def m # c`: CRuby reads the comment before the newline it reduces the empty params on
    def on_params(*a)
      if (l = @__last_loc).is_a?(LineEnd__)
        at = [l.end_line, l.end_column]
        k = (@__ti...@__toks.size).find { |i| (@__toks[i][0] <=> at) >= 0 }
        __settle(k) if k
      end
      super
    end
    private :on_params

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
          out[-1] = [pr[0], :on_tstring_content, pr[2], pr[3]] if pr && pr[1] == :on_ignored_sp   # before `#{` (visit_heredoc_node gives it)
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
            if n == :on_parse_error
              define_method(n) do |msg, *a, &b|
                if msg.is_a?(CompileErrorMessage__)
                  compile_error(String.new(msg))
                elsif (l = @__last_loc) && l.slice == "\n"   # CRuby has read the newline the input ends with
                  sc = @column
                  @column += 1
                  begin
                    @__outer.__send__(n, msg, *a, &b)
                  ensure
                    @column = sc
                  end
                else
                  @__outer.__send__(n, msg, *a, &b)
                end
              end
            elsif parser[n]
              # CRuby reduces after reading the node's last token, so lineno/column are at its end
              define_method(n) do |*a, &b|
                l = @__last_loc or return @__outer.__send__(n, *a, &b)
                return nil if __eof_mute?(n, l)
                sl, sc = @lineno, @column
                @lineno, @column = l.end_line, l.end_column
                begin
                  @__outer.__send__(n, *a, &b)
                rescue Exception => e
                  @__user_exc = e
                  raise
                ensure
                  @lineno, @column = sl, sc
                end
              end
            else
              define_method(n) do |*a, &b|
                # the `end` prism made up for one missing at the end of the input (zero length) is no token CRuby read
                return a[0] if @__eof_at && n == :on_kw && (l = @__last_loc) && l.length == 0
                @__outer.__send__(n, *a, &b)
              rescue Exception => e
                @__user_exc = e
                raise
              end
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

    def parse(src, filename = "(ripper)", lineno = 1) = new(src, filename, lineno).parse   # a subclass's handlers run
    def lex(src, filename = "-", lineno = 1, raise_errors: false)
      __heredoc_end_state(__impl.lex(__source(src), filename, lineno, raise_errors: raise_errors))
    end
    # CRuby's lexer gives a heredoc's end the state it had at the opener (its body tokens already have it)
    def __heredoc_end_state(toks)
      begs = []
      toks.each do |t|
        case t[1]
        when :on_heredoc_beg then begs << t[3]
        when :on_heredoc_end then (st = begs.shift) and t[3] = st
        end
      end
      toks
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
    return args[0] if name.start_with?("on_") && __impl_event?(name)
    return nil if FWD_EXTRA__.include?(name)
    super
  end
  def respond_to_missing?(name, priv = false)   # private in CRuby's Ripper too
    (priv && name.start_with?("on_") && __impl_event?(name)) || super
  end
  private def __impl_event?(name)   # the translator's on_parse_error is public
    Ripper.__impl.private_method_defined?(name) || Ripper.__impl.public_method_defined?(name)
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
