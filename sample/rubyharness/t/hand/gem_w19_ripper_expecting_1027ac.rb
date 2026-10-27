# yard-junk (2026-10-27, 12): Ripper's parse error for an unclosed paren / array / hash at end of input names the closer
# bison expects ("expecting ')'"); a bare `(` names none
require "ripper"
class P < Ripper; def on_parse_error(m) = ($e << m); def compile_error(m) = ($e << [:ce, m]); end
["(foo\n", "foo(1\n", "[1, 2\n", "{a: 1\n", "(foo\n x = 1\n", "foo(1\nbar\n", "a = (1 +\n", "def m(a\n", "p((1)\n", "x = [1, (2\n", "foo(bar(1)\n", "(\n"].each do |s|
  $e = []; P.new(s).parse; p [s, $e]
end
