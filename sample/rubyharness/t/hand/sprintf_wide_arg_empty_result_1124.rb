# "%s" % <UTF-16/32 の文字列>: 結果がまだ空なら引数の符号化になる（"a%s" は互換なしの CompatibilityError）。test_sprintf の test_dangling_pointer_after_encoding_set から（11/24）
def t(l) = (begin; r = yield; p [l, r, r.encoding, r.valid_encoding?]; rescue Exception => e; p [l, e.class, e.message]; end)
str = "Ł" * 3
[Encoding::UTF_16BE, Encoding::UTF_16LE, Encoding::UTF_32BE, Encoding::UTF_32LE].each do |enc|
  s = str.encode(enc)
  t(enc.name) { "%s" % s }
  t(enc.name + "f") { format("%s", s) }
  t(enc.name + "-pad") { "%5s" % s }
  t(enc.name + "-pre") { "a%s" % s }
  t(enc.name + "-two") { "%s%s" % [s, "b"] }
  t(enc.name + "-c") { "%c" % s }
end
t(:mixed) { "%s%s" % ["あ", "\xa4\xa2".dup.force_encoding("EUC-JP")] }
t(:ascii) { "%s" % "abc".encode("UTF-16LE").force_encoding("US-ASCII") }
