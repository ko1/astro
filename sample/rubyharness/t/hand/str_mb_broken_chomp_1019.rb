# broken multi-byte subjects/separators, chomp with a foreign-encoding newline, each_line char heads, wide succ
def t(label)
  r = yield
  p [label, r]
rescue Exception => ex
  p [label, ex.class, ex.message]
end
e = ->(x) { x.dup.force_encoding("EUC-JP") }

t(:sub_broken) { e.("\xA1").sub(Regexp.new("\x80".b), "".b) }
t(:match_broken) { e.("\xA1") =~ /a/ }
t(:scan_compat) { "\u0080".scan("\x80".b) }
t(:scan_broken_pat) { "あ".scan(e.("\xa4")) }
t(:scan_broken_subj) { e.("\xA1").scan("\x80".b) }
t(:split_broken_sep) { "abc".split(e.("\xff")) }
t(:split_broken_both) { "a\xffb".split(e.("\xff")) }
t(:split_broken_self) { e.("\xA1").split("a") }
t(:split_usascii) { "a\x80b".force_encoding("US-ASCII").split("b") }
t(:lines_eucjp) { e.("\xa1\xa1").lines(e.("\xa1")) }
t(:lines_eucjp2) { e.("a\xa1\xa1b\xa1").lines(e.("\xa1")) }
t(:succ16) { ["A9", "Z", "zz", "a9", "9"].map { |s| s.encode("UTF-16LE").succ.encode("UTF-8") } }
t(:succ32) { "Zz".encode("UTF-32BE").succ.encode("UTF-8") }

encs = %w[UTF-8 UTF-16LE UTF-16BE UTF-32LE EUC-JP US-ASCII BINARY].map { |x| Encoding.find(x) }
bad = []
encs.each do |e1|
  encs.each do |e2|
    ["abc\n", "abc\r\n"].each do |str|
      ["", "\n"].each do |rs|
        r = str.encode(e1).chomp(rs.encode(e2)) rescue $!.class
        r2 = (s = str.encode(e1).dup; s.chomp!(rs.encode(e2)); s) rescue $!.class
        bad << [e1, e2, str, rs] unless r == "abc".encode(e1) && r2 == "abc".encode(e1)
      end
    end
  end
end
p bad
t(:chomp_para) { ["abc\r\n\n".chomp(""), "abc\n\r\n".chomp(""), "abc\r\r\n".chomp(""), "".chomp(e.("\xa4\xa2")), "a".chomp("abc")] }
t(:chomp_compat) { "あ".chomp(e.("\xa4\xa2")) }
