# Top-level constants as CRuby boots them: no ARGFClass / ArithmeticSequence / StringIO (until required),
# SyntaxSuggest (autoload) and UnicodeNormalize present.  A main script that does not parse is reported through
# SyntaxError#detailed_message (syntax_suggest's "Unmatched keyword" first), and -c in CRuby's "ruby: file: ..." form.
# String#delete / squeeze check their arguments in CRuby's order around an empty or frozen receiver.
require "rbconfig"
require "tmpdir"
p %i[ARGFClass ArithmeticSequence StringIO SyntaxSuggest UnicodeNormalize].map { Object.const_defined?(_1, false) }
p Object.autoload?(:SyntaxSuggest), defined?(Enumerator::ArithmeticSequence), ARGF.class.name
require "stringio"
p defined?(StringIO), StringIO.new(+"a\nb").gets

ruby = RbConfig.ruby
Dir.mktmpdir do |d|
  f = File.join(d, "bad.rb")
  File.write(f, "def foo\n  if x\n    1\nend\n")
  out = IO.popen([ruby, f, err: [:child, :out]], &:read)
  p $?.exitstatus, out.include?("Unmatched keyword, missing `end' ?"), out.lines.grep(/syntax errors? found \(SyntaxError\)/).size
  p out.index("Unmatched") < out.index("(SyntaxError)")
  out = IO.popen([ruby, "--disable-syntax_suggest", f, err: [:child, :out]], &:read)
  p out.include?("Unmatched"), out.lines.first.end_with?("syntax errors found (SyntaxError)\n")
  out = IO.popen([ruby, "-c", f, err: [:child, :out]], &:read)
  p $?.exitstatus, out.lines.first.sub(ruby, "RUBY").sub(f, "FILE")
end

p "".delete("x", {}), "".delete, ("".delete!("a")), "".freeze.delete!("a")
p((("".squeeze(1)) rescue $!.class), (("".freeze.squeeze!("a")) rescue $!.class))
p(((+"ab").freeze.delete!(1) rescue $!.class), ((+"ab").freeze.delete!("a") rescue $!.class))
o = Object.new; def o.to_str = (puts "to_str"; "a")
p "".delete(o), "x".delete(o)
