# \xHH escapes in EUC-JP / Shift_JIS / binary / US-ASCII regexps
s = "\xa3\xb0\xa3\xb1".force_encoding("euc-jp")
p s.gsub(/\xa3\xb1/e, "z")
p s =~ /\xa3\xb1/e
p s.sub(/[\xa3\xb1]/e, "q")
t = "\x82\xa0\x82\xa2".force_encoding("sjis")
p t.gsub(/\x82\xa2/s, "x")
p "a\\xb".force_encoding("euc-jp") =~ /\\xb/e

e = ->(x) { x.dup.force_encoding("euc-jp") }
[eval(e.('/\xc2\xa1/')), eval(e.("/\xc2\xa1/")), eval('/\xc2\xa1/'.b), eval("/\xc2\xa1/".b),
 eval('/\xc2\xa1/'.force_encoding("us-ascii")), eval('/a/'.b)].each do |r|
  p [r.encoding, r.fixed_encoding?]
end
r = eval('/\xc2\xa1/'.b)
p r =~ "\xc2\xa1".b
begin
  r =~ "\xc2\xa1".force_encoding("euc-jp")
  p :no_error
rescue Encoding::CompatibilityError => ex
  p ex.class
end

src = <<'RUBY'
# coding: US-ASCII
s = '\xc2\xa1'
r = /#{s}/
p [r.encoding, r.fixed_encoding?, r.options]
r = /a#{s}/
p [r.encoding, r.options]
r = /#{ }\xc2\xa1/u
p [r.encoding, r.source.encoding, r.options]
r = /#{ }\xc2\xa1/
p [r.encoding, r.options]
p [/#{ }/u.encoding, /#{ }/.encoding]
RUBY
eval(src.force_encoding("us-ascii"))
s = '\xc2\xa1'
r = /#{s}/
p [r.encoding, r.fixed_encoding?, r.options]
