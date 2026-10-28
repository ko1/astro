# every encoding keeps its own identity on a String at once (koruby's header index held 28 named ones)
strs = Encoding.list.map { |e| "a".dup.force_encoding(e) }
p strs.zip(Encoding.list).count { |s, e| s.encoding != e }
p strs.map { _1.encoding }.uniq.size == Encoding.list.size
# copies keep it: dup, +, *, slice, b.force_encoding
p strs.zip(Encoding.list).count { |s, e| s.dup.encoding != e || (s * 2).encoding != e || s[0, 1].encoding != e }
# encode into many encodings and back
rt = Encoding.list.filter_map { |e| ("&#39;".encode(e) rescue nil) }
p rt.all? { |s| s.encode("UTF-8") == "&#39;" }
p rt.map(&:encoding).uniq.size == rt.size
# a String still grows after its encoding is set
s = "x".dup.force_encoding(Encoding.list.last)
1000.times { s << "y".b.force_encoding(Encoding.list.last) }
p s.bytesize, s.encoding == Encoding.list.last
