# IO#gets with a separator on an EUC-JP stream: a match that straddles two characters is no separator (CRuby).
str = "\xa2\xa4\xa4\xa2\xa4\xa4\xa4\xa6\xa4\xa8\xa4\xaa".force_encoding("euc-jp")
rs = "\xa4\xa4".force_encoding("euc-jp")
r, w = IO.pipe
r.set_encoding("euc-jp")
w << str; w.close
p r.gets(rs), r.gets(rs), r.gets(rs)
r2, w2 = IO.pipe
r2.set_encoding("euc-jp"); w2 << "\xa4\xa2\n\xa4\xa4"; w2.close
p r2.gets, r2.gets
