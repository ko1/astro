# gsub / sub: an ASCII-only first piece does not hand its encoding to the result when both encodings are ASCII-compatible
a = "hello world".force_encoding("UTF-8")
b = "hi".force_encoding("US-ASCII")
p a.gsub(/hello/, b).encoding, a.sub(/hello/, b).encoding, a.gsub("hello", b).encoding
e = "\xa4\xa2".force_encoding("euc-jp")
p e.sub(/./, '\&').encoding, e.gsub(/./, '\&').encoding, e.gsub(/./) { $& }.encoding
p "abc".sub(/b/, "\xa1\xa1".force_encoding("euc-jp")).encoding
p "abc".force_encoding("US-ASCII").gsub("b", "é").encoding
p "abc".force_encoding("US-ASCII").gsub(/a/, "x".force_encoding("UTF-8")).encoding
# not ASCII-compatible: the first piece still decides (mail's ISO-2022-JP / UTF-32BE blocks)
p "ab".gsub(/./) { |s| s.encode("UTF-32BE") }.encoding
