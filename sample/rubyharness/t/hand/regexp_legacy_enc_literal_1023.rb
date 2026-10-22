# A Regexp literal of an EUC-JP / Windows-31J source keeps that encoding (#source, #encoding), is checked and matched
# in its decoded form (EUC-JP's "\xA3\xE1" read as UTF-8 swallowed the ")" after it: "unmatched parenthesis"), and folds
# case for full-width letters.  RubyVM::InstructionSequence.compile keeps a first-line magic comment in force.
def ev(enc, code) = eval("# coding: #{enc}\n#{code}".b.force_encoding("UTF-8"))
e = "\xA3\xE1".b; ea = "\xA3\xC1".b
p ev("euc-jp", "/(#{e})(a)\\1\\2/i =~ \"#{e}a#{e}A\""), ev("euc-jp", "/(#{e})\\1/ =~ \"#{e}#{e}\""), ev("euc-jp", "/#{e}/i =~ \"#{ea}\"")
p ev("euc-jp", "r = /(#{e})/; [r.source.encoding, r.encoding, r.source.bytesize]")
begin; ev("euc-jp", "/#{e})/"); rescue SyntaxError => x; p x.class; end
s = "\x82\x60".b
p ev("windows-31j", "/(#{s})\\1/i =~ \"#{s}#{s}\""), ev("windows-31j", "/(#{s})/.encoding")
src = "# vim: set fileencoding=euc-jp\n\"#{e}\".encoding\n".b.force_encoding("UTF-8")
p RubyVM::InstructionSequence.compile(src).eval
begin; RubyVM::InstructionSequence.compile("# c\n\n1 +\n"); rescue SyntaxError => x; p x.message.lines.first; end
p RubyVM::InstructionSequence.compile("# frozen_string_literal: true\n\"a\".frozen?").eval
