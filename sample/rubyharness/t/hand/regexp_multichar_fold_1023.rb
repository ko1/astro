# /i folds a character whose full case fold is several codepoints (ß → ss, ﬁ → fi, İ → i̇) both ways and inside a
# class, as Onigmo does: astrogre had only the simple one-to-one folds.  A backref still compares one-to-one.
p [/ß/i =~ "xss", /ß/i =~ "SS", /ẞ/i =~ "sS", /ss/i =~ "ß", /SS/i =~ "ẞ", /s/i =~ "ß", /ß/ =~ "ss"]
p [/[ß]/i =~ "ss", /[ßz]+$/i =~ "zssz", /[^ß]/i =~ "ss", /ß+/i.match("ssßSS")[0], /(ß)\1/i =~ "ßss", /^(ß)\1$/i =~ "ssss"]
p [/ﬀ/i =~ "FF", /ff/i =~ "ﬀ", /first/i.match("the ﬁrst")[0], /x(st)y/i.match("xﬆy")[1], /İ/i =~ "i̇", /ǰ/i =~ "J̌"]
p "Straße STRASSE strasse".scan(/strasse/i), "MASSE".gsub(/ß/i, "-"), "ﬁne fine".split(/fi/i)
l = "\xDF".b.force_encoding("ISO-8859-1")
p Regexp.new(l, Regexp::IGNORECASE) =~ "SS".encode("ISO-8859-1"), Regexp.new("^SS$", Regexp::IGNORECASE) =~ l
