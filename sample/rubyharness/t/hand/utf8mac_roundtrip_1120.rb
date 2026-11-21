# UTF8-MAC both ways over every codepoint of the blocks that decompose (U+0000-3FFF, A000-DFFF, F000-FFFF: all of them, by CRuby)
# and every 997th elsewhere below U+100000, as digests (the whole range took 10 s, too long under GC stress)
mac = Encoding::UTF8_MAC
dig = ->(s) { b = s.bytes; [b.size, b.each_with_index.sum { |x, i| x * (i % 9973 + 1) } % 1_000_000_007] }
cps = ((0...0x4000).to_a + (0xA000...0xD800).to_a + (0xF000...0x10000).to_a + (0x4000...0x100000).step(997).to_a).reject { |c| c.between?(0xD800, 0xDFFF) || (c >= 0xE000 && c < 0xF000 && c % 997 != 0) }.uniq.sort
cps.each_slice(0x2000).with_index do |sl, k|
  s = sl.pack("U*")
  d = s.encode(mac)
  back = d.encode("UTF-8")
  p [k, dig.(d), dig.(back), back == s]
end
# the composition by itself: base + mark pairs, marks in odd orders, Hangul jamo runs
marks = [0x300, 0x301, 0x302, 0x303, 0x308, 0x30A, 0x30C, 0x323, 0x327, 0x328, 0x345, 0x3099, 0x309A]
bases = "AEIOUaeiouCcNnSsZzYyKkGgΑΩαωικυ".codepoints + [0x304B, 0x30AB, 0x306F, 0x30CF, 0x1100, 0x1161, 0xAC00]
combos = bases.flat_map { |b| marks.flat_map { |m| [[b, m], [b, m, 0x301], [b, 0x323, m]] } }
s = combos.map { |c| c.pack("U*") }.join("|").force_encoding(mac)
r = s.encode("UTF-8")
p dig.(r), r.codepoints.count { _1 > 0x7F }
p [0x1100, 0x1161, 0x11A8, 0x1100, 0x1161, 0x1100].pack("U*").force_encoding(mac).encode("UTF-8").codepoints.map { "%X" % _1 }
p ("\u{100000}".encode(mac) rescue $!.class), "\u{10FFFF}".force_encoding(mac).encode("UTF-8").bytesize
p "é".force_encoding(mac).encode("UTF-16LE").bytes, "é".encode("UTF-16LE").force_encoding("UTF-16LE").encode(mac).bytes
ec = Encoding::Converter.new("UTF-8", "UTF8-MAC")
p ec.convert("é가").bytes, ec.finish
