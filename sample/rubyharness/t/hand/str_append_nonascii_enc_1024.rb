# Appending a String whose encoding is not ASCII-compatible (UTF-32BE, ISO-2022-JP): an empty piece is nothing and an
# empty result takes the piece's encoding (rb_enc_cr_str_buf_cat), in gsub / sub / join as in <<; the error names
# (result, piece) (mail's b_value_decode)
def t; r = yield; [r, r.encoding]; rescue => e; [e.class, e.message]; end
u32 = "\x00\x00\x00a".dup.force_encoding("UTF-32BE")
p t { s = +""; s << u32 }
p t { s = +"x"; s << u32 }
p t { s = u32.dup; s << "" }
p t { s = u32.dup; s << "b" }
p t { "" + u32 }
p t { u32 + "" }
p t { [u32].join }
p t { ["", u32].join }
p t { "#{u32}" }
p t { +"" << "abc".dup.force_encoding("ISO-2022-JP") }
p t { "a".gsub("a") { u32 } }
p t { "ab".gsub("a") { u32 } }
p t { "a".sub(/a/, u32) }
def tg(s, enc, bytes)
  r = s.gsub(/=\?([^?]+)\?B\?([^?]*)\?=/) { bytes.dup.force_encoding(enc) }
  [r, r.encoding]
rescue => e
  [e.class, e.message]
end
p tg("=?x?B?y?=", "ISO-2022-JP", "abc")
p tg("=?x?B?y?=", "UTF-32BE", "\x00\x00\x00a")
p tg("=?x?B?y?==?x?B?y?=", "UTF-32BE", "\x00\x00\x00a")
p tg("=?x?B?y?= =?x?B?y?=", "ISO-2022-JP", "abc")
p tg("pre =?x?B?y?=", "ISO-2022-JP", "abc")
p tg("=?x?B?y?= tail", "ISO-2022-JP", "abc")
p tg("é =?x?B?y?=", "ISO-8859-1", "\xe9")
p tg("=?x?B?y?=", "UTF-8", "")
def te; r = yield; r.encoding; rescue => e; [e.class, e.message]; end
u32 = "\x00\x00\x00a".dup.force_encoding("UTF-32BE"); e = "".dup.force_encoding("ISO-8859-1")
p te { [""].join }, te { [e].join }, te { [e, ""].join }, te { [e, "a"].join }, te { ["", u32].join }, te { ["", "", u32].join }
p te { [u32, ""].join }, te { ["", u32, "a"].join }, te { ["", u32].join(",") }, te { [[""], u32].join }, te { [u32].join }
