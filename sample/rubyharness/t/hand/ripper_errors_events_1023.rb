# Ripper as CRuby's parser reports errors and orders a few events (rufo / syntax_tree read these):
# - one syntax error, "syntax error, unexpected X[, expecting 'Y']", at the token (past a final newline);
#   an unterminated literal is compile_error alone, at the body it was reading
# - `"foo": v` gives label_end before the symbol's event; __END__ comes last, before program;
#   a target list's trailing comma has no excessed_comma (a block's `|a,|` has one, after the comma)
require "ripper"
class P < Ripper
  def on_parse_error(m) = (puts "  PE #{m.inspect} @#{lineno}:#{column}")
  def compile_error(m) = (puts "  CE #{m.inspect} @#{lineno}:#{column}")
end
["a do", "foo\n<>\nbar", "def f(", "1 +", "foo(1,", "class X", "x = [1, 2", "def foo\n  bar\n\n",
 "foo(\n  bar\n  baz\n\n", "if x\n  y\n", "f(1 2)", "end", "p(", "foo &&", "x = 1 +\n", "foo do 1",
 "class X\n  y", "x.each do |a|\n a", "x.each do |a|", "def f\n", "case x\nwhen 1\n 2",
 "f+\"foo", "\"abc", "x = 'ab\ncd", "/ab", "%w(a", "<<E\nx", "`ab", ":\"ab", "def f; BEGIN {}; end"].each do |c|
  puts "== #{c.inspect}"
  P.new(c).parse
end
class Ev < Ripper
  (SCANNER_EVENTS + PARSER_EVENTS).each do |e|
    define_method(:"on_#{e}") { |*a| (@log ||= []) << e if e.to_s =~ /label|dyna|comma|excess|__end__|program/; e }
  end
  attr_reader :log
end
["{ \"foo\": \"bar\" }", "{ \"foo \#{bar}\": 1 }", "f('x': 1)", "a, = b", "for a, in b do end", "f { |a,| }",
 "foo = bar\n\n__END__\nabc\n", "x = 1\n__END__\n"].each do |src|
  ev = Ev.new(src); ev.parse; p ev.log
end
p Ripper.sexp("x = 1\n__END__\nq\n"), Ripper.new("x\n__END__\n").tap(&:parse).end_seen?
# an error at the end of the input: nothing is reduced (ripper-tags sees no class left open)
class Tags < Ripper
  def on_class(name, *) = (puts "class #{name.inspect}"; super)
end
Tags.new("class Test\nprivate\n  def abc() end\n  def ghi() end\n").parse
p Ripper.sexp("not()"), Ripper.sexp("not ()"), Ripper.sexp("not (1)"), Ripper.sexp("not(1)")   # `not ()`: a paren of void_stmt
