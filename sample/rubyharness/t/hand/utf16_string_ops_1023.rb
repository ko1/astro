# UTF-16/32 strings: hex / oct need an ASCII-compatible encoding (CompatibilityError), so does a strftime format
# (ArgumentError); casecmp folds an ASCII code unit only and orders the rest by bytes; split(" ") is awk mode on code
# units; chop drops a whole surrogate pair.
def t = (yield rescue [$!.class, $!.message])
b = ->(s) { s.encode("UTF-16BE") }
p t { Time.at(0).strftime("aa".dup.force_encoding("utf-16be")) }, t { "ff".encode("utf-16le").hex }, t { "77".encode("utf-32be").oct }
p "\0A".dup.force_encoding("UTF-16BE").casecmp("\0a".dup.force_encoding("UTF-16BE")), "\0A".dup.force_encoding("UTF-16LE").casecmp("\0a".dup.force_encoding("UTF-16LE"))
p "A\0".dup.force_encoding("UTF-16LE").casecmp("a\0".dup.force_encoding("UTF-16LE")), b.("aB").casecmp(b.("Ab")), b.("a").casecmp(b.("ab")), b.("é").casecmp(b.("É"))
ary = ["01".dup.force_encoding("UTF-16LE"), "10".dup.force_encoding("UTF-16LE")]
p ary.sort { |x, y| x.casecmp(y) } == ary.sort { |x, y| x <=> y }
p b.(" ab cd ").split(b.(" ")).map { _1.encode("UTF-8") }, b.("a\tb\n c").split(b.(" ")).size, b.(" a  b ").split(b.(" "), -1).size
p "x y".encode("UTF-32LE").split(" ".encode("UTF-32LE")).map { _1.encode("UTF-8") }, b.("x y").split.map { _1.encode("UTF-8") }
sl = "\u{20bb7}".encode("UTF-16LE"); sb = "\u{20bb7}".encode("UTF-16BE")
p sl.chop, sb.chop, (sl + "a".encode("UTF-16LE")).chop == sl, "\u{20bb7}".encode("UTF-32BE").chop, b.("ab").chop.encode("UTF-8")
