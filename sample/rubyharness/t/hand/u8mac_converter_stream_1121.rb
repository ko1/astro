# The UTF8-MAC -> UTF-8 converter holds the last character until the next one (or #finish) shows whether it composes
ec = Encoding::Converter.new("UTF8-MAC", "UTF-8")
r = [ec.convert("e"), ec.convert("́"), ec.convert("xᄀ"), ec.convert("ᅡ"), ec.finish]
p r, r.join.unpack("U*")
ec = Encoding::Converter.new("UTF8-MAC", "UTF-8")
p [ec.convert("à"), ec.finish]
ec = Encoding::Converter.new("UTF8-MAC", "UTF-8")
src = +"é"; dst = +""
p ec.primitive_convert(src, dst, nil, nil, partial_input: true), dst, src
p ec.primitive_convert(+"̀", dst, nil, nil), dst.unpack("U*")
ec = Encoding::Converter.new("UTF8-MAC", "UTF-16LE")
p [ec.convert("か"), ec.convert("゙"), ec.finish].map(&:bytes)
p "é".encode("UTF-8", "UTF8-MAC").unpack("U*")
File.binwrite("u8mac_stream.txt", ("káが\n" * 3000).b)
s = File.read("u8mac_stream.txt", mode: "r:UTF8-MAC:UTF-8")
p s.size, s.encoding, s[0, 6].unpack("U*")
File.open("u8mac_stream.txt", "r:UTF8-MAC:UTF-8") { |f| p f.gets.unpack("U*"), f.gets.unpack("U*") }
File.delete("u8mac_stream.txt")
