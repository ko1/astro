# m17n: substring search at character heads, broken needles, separator encoding checks (2026-10-17)
def e(str) = str.dup.force_encoding("EUC-JP")
p e("\xa1\xa2\xa3\xa4").include?(e("\xa3")), e("\xa3\xb0\xa3\xb1\xa3\xb2\xa3\xb3\xa3\xb4").include?(e("\xb0\xa3")), "abcdef".include?("def")
s = e("\xa3\xb0\xa3\xb1\xa3\xb2\xa3\xb3\xa3\xb4"); p s.index(e("\xb3\xa3")), e("\xa1\xa2\xa3\xa4").index(e("\xa3")), e("\xa1\xa2\xa3\xa4").rindex(e("\xa3")), s.rindex(e("\xb1\xa3")), s.index(e("\xa3\xb2")), s.rindex(e("\xa3\xb2"))
p "aあい".index("い"), "aあい".rindex("あ"), "\xff\xfe".index("\xff"), "ab\xffc".include?("\xff")
def e(str) = str.dup.force_encoding("EUC-JP"); def a(str) = str.b; def s(str) = str.dup.force_encoding("Windows-31J"); def u(str) = str.dup.force_encoding("UTF-8")
x = e("\xa3\xb0\xa3\xb1\xa3\xb2\xa3\xb3\xa3\xb4")
p((x.chomp(s("\xa3\xb4")) rescue $!.class), (x.dup.chomp!(s("\xa3\xb4")) rescue $!.class), (x.each_line(a("\xa3\xb1")) {} rescue $!.class), (x.lines(a("\xa3\xb1")) rescue $!.class))
p x.chomp(e("\xa3\xb4")).bytesize, e("\xa4\xa2\nfoo").lines.size, "abc".chomp("c".b), "abc".lines("b".b)
def t = (yield rescue $!)
r = Regexp.new("\xc2\xa1".force_encoding("EUC-JP"))
p r.encoding, r.fixed_encoding?
p t { r =~ "\xc2\xa1".force_encoding("UTF-8") }, t { r =~ "a" }, t { r =~ "\xc2\xa1".b }, t { r =~ "\xc2\xa1".force_encoding("EUC-JP") }
p t { "\xc2\xa1".force_encoding("UTF-8").match?(r) }, t { "\xc2\xa1".force_encoding("UTF-8").sub(r, "x") }, t { "\xc2\xa1".force_encoding("UTF-8").scan(r) }
