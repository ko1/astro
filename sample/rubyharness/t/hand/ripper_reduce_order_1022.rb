# A Ripper subclass sees each construct's events in CRuby's reduce order (yard takes node sources from it):
# a string's closing before the literal, %w() elements one token late, a rescue clause after the keyword that
# ends it, assign_error for a constant set in a method (the parse goes on), and lineno at the node's end.
require 'ripper'
class R < Ripper
  (SCANNER_EVENTS + PARSER_EVENTS).each do |e|
    define_method(:"on_#{e}") { |*a| (@log ||= []) << [e, lineno]; a[0] }
  end
  attr_reader :log
  SKIP = %i[sp nl ignored_nl semicolon stmts_new stmts_add program void_stmt var_ref vcall var_field ident const op]
  def self.show(src)
    r = new(src)
    r.parse
    p [r.error?, r.log.reject { |e, _| SKIP.include?(e) }]
  end
end
R.show("X = 'foo'\n")
R.show("Foo = :''\n")
R.show("x = ''\ny = ``\nz = `ls`\n")
R.show(":\"a\#{1}b\"\n")
R.show("%w(  A  B  C  )\n")
R.show("%W(a b\#{1}c d)\n%w()\n%i[x y]\n%I[x]\n")
R.show("begin; X; rescue => e; Y end\n")
R.show("def m; A; rescue Y; B end\n")
R.show("begin\n a\nrescue A\n b\nelse\n d\nensure\n e\nend\n")
R.show("def m; C = 1; ::D = 2; end\n")
R.show("module M\n  class B\n    def x; end\n  end\nend\n")
