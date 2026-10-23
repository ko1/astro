# Ripper and <<~ heredocs as CRuby's parser gives them (rufo / syntax_tree build on these):
# - the indent is each non-blank line's leading whitespace, so a line starting with `#{` has none;
#   the whitespace before a `#{` is a tstring_content the dedent empties; a "\n" is never dedented;
#   only blank lines: width INT_MAX
# - heredoc_end comes before heredoc_dedent / string_literal (before the last add when not dedented),
#   with the opener's lex state
# - Ripper.parse on a subclass runs the subclass's handlers
require "ripper"
class Ev < Ripper
  (SCANNER_EVENTS + PARSER_EVENTS).each do |e|
    define_method(:"on_#{e}") { |*a| (@log ||= []) << e if e.to_s =~ /heredoc|literal|string|embexpr/; e }
  end
  attr_reader :log
end
[
  "<<~EOF\n  \#{1}      \#{2}\nEOF\n",
  "<<~EOF\n  \#{1} b\n    c \#{2}  d\n  e\nEOF\n",
  "<<~EOF\n    \#{1} \#{2}\#{3} x\n  y\nEOF\n",
  "<<~EOF\n  \#{1}\n\#{2}  z\nEOF\n",
  "<<~EOF\n\t  \#{1}\n  \t\#{2}\n   z\nEOF\n",
  "x = <<~E\nE\n", "x = <<~E\n  \n\t\nE\n", "x = <<~E\na\nE\n",
  "x = <<-E\n  \#{1}\n  b\n  E\n", "x = <<-`E`\n  a\n  E\n", "p <<~`E`\n  \#{1}x\nE\n",
  "foo(<<~A, <<-B)\n  a\nA\n b\n  B\n",
].each do |src|
  p Ripper.sexp(src)
  p Ripper.lex(src).map { |pos, ev, tok, st| [pos, ev, tok, st.to_s] }
  ev = Ev.new(src); ev.parse; p ev.log
end
class PE < Ripper
  def on_parse_error(msg) = raise(SyntaxError, "parse error")
end
p((PE.parse("a do") rescue $!.class)), Ripper.parse("a = 1")
