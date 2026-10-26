# end-of-input errors: what bison reduced before the error comes first (the block, with no `end` token read), and a
# subclass's on_parse_error can call super (CRuby's _dispatch_1)
require "ripper"
class E < Ripper
  def on_parse_error(m) = (p [:err, m, lineno, column]; super)
  def compile_error(m) = p([:ce, m, lineno, column])
end
["foo do 1", "f+\"foo", "foo do\n 1", "def a\n 1"].each { |s| print s.inspect, " "; E.new(s).parse }

class NoEnd < StandardError; end
class T < Ripper   # syntax_tree's do_block: it looks for the `end` keyword it was given
  def initialize(*) = (super; @kws = [])
  def on_kw(k) = (@kws << k; k)
  def on_do_block(*a) = (@kws.include?("end") ? a : raise(NoEnd, "no end at #{column}"))
  def on_parse_error(m) = raise("parse error at #{column}")
end
["foo do 1", "foo do 1 end", "foo do\n"].each do |s|
  begin
    T.new(s).parse
    p [s, :ok]
  rescue => e
    p [s, e.class, e.message]
  end
end
class C < Ripper
  def on_def(*a) = (p [:def, a[0]]; a)
  def on_class(*a) = (p [:class]; a)
  def on_parse_error(m) = p(:err)
end
C.new("class Foo\n  def a; end\n").parse
C.new("class Foo\n  def a; end\nend\n").parse
