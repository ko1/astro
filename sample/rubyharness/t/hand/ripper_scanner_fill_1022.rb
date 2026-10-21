# A Ripper subclass that handles scanner events sees sp / semicolon / comma / nl / comments in source order,
# as CRuby's lexer gives them (yard counts characters with them). prism's translator omits those; koruby
# fills them in from Ripper.lex, with a heredoc's body read right after its opener.
require 'ripper'
class R < Ripper
  SCANNER_EVENTS.each { |e| define_method(:"on_#{e}") { |tok| (@log ||= []) << [e, tok, lineno, column]; tok } }
  attr_reader :log
end
src = <<~'RUBY'
  # frozen_string_literal: true
  module M
    # a comment
    # another one
    class X; def foo(a, b = 1, *c); a + b; end; end
    x = foo(<<~EOS, 2,
      body #{1 + 2}
    EOS
            3)
    y = [1, 2,
         3].map { |v| v * 2 } # trailing
      .select(&:even?)
  =begin
  doc
  =end
    z = { a: 1, "b" => 2 }; w = x ? y : z
  end
RUBY
r = R.new(src)
r.parse
r.log.each { |t| p t }
