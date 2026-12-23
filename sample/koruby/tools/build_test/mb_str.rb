# --build links astrogre's naraku (multibyte schemes): strings of several encodings, a regexp, a Hash, an exception
s = "日本語テキスト abc"
p s.chars.size, s.reverse, s[2, 3], s.index("テ"), s.valid_encoding?
%w[EUC-JP Shift_JIS UTF-16LE GB18030].each do |e|
  t = s.encode(e)
  p [e, t.length, t.bytesize, t.chars.last.encode("UTF-8"), t.valid_encoding?]
end
p s.scan(/\p{Han}+|[a-z]+/), "\xE3\x81".valid_encoding?, "\xE3\x81x".scrub("?")
h = s.each_char.group_by(&:bytesize).transform_values(&:size)
p h, (1..5).sum { |i| i * i }, 2**70
begin
  raise ArgumentError, "だめ"
rescue => e
  p e.message, e.class
end
