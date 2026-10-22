# A Ripper subclass on source with a syntax error still sees the events CRuby's recovering parser gives: the parse
# errors, then the module / def / class around them (prism's recovered tree is walked); Ripper.sexp stays nil.
require 'ripper'
class T < Ripper
  def on_module(*a) = (@log ||= []) << [:module, lineno]
  def on_class(*a) = (@log ||= []) << [:class, lineno]
  def on_parse_error(m) = (@log ||= []) << [:err, lineno]
  def on_def(*a) = (@log ||= []) << [:def, lineno]
  attr_reader :log
end
src1 = "module M\n  alias :\"im_\#{i}\" :foo\n  alias \"im_\#{i}\" :foo\nend\n"
src2 = "class NT < A::B\n<% unless x -%>\n  fixtures :all\n<% end -%>\n  def t; end\nend\n"
[src1, src2].each { |s| t = T.new(s); r = t.parse; p [t.log.reject { _1[0] == :err }, t.log.any? { _1[0] == :err }, t.error?] }
p Ripper.sexp(src1), Ripper.sexp_raw(src2)
