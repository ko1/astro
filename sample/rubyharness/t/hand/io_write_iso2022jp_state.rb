# An ISO-2022-JP IO keeps one converter across writes (the shift state carries over) and resets it at #close,
# whatever encoding each written string is in (CRuby's writeconv_asciicompat).
r, w = IO.pipe
w.set_encoding("iso-2022-jp:utf-8")
w << "あ"
w << "い"
w.close
p r.read.b
r, w = IO.pipe
w.set_encoding("iso-2022-jp")
w << "あ"
w << "\x82\xa2".force_encoding("sjis")
w.sync = false
w << "a"
w.close
p r.read.b
r, w = IO.pipe
w.set_encoding("euc-jp")
w << "あ"; w.close
p r.read.b
