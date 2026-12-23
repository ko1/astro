# Generate builtins/transcode_tables.h from CRuby's own encoding data.
#
#   ruby tools/gen_transcode.rb > builtins/transcode_tables.h
#
# Single-byte encodings become a 128-entry uint16 table (0x80..0xFF -> codepoint,
# 0xFFFF = undefined).  Multi-byte legacy encodings become two sorted arrays
# (byte-sequence -> codepoint and codepoint -> byte-sequence) so both directions
# are a binary search.  The ASCII range is never tabulated: every encoding here
# is ASCII-transparent below 0x80.  PAGED (below) are a third form, for encodings
# close to one another.

SINGLE = %w[
  ISO-8859-1 ISO-8859-2 ISO-8859-3 ISO-8859-4 ISO-8859-5 ISO-8859-6 ISO-8859-7
  ISO-8859-8 ISO-8859-9 ISO-8859-10 ISO-8859-11 ISO-8859-13 ISO-8859-14
  ISO-8859-15 ISO-8859-16
  Windows-1250 Windows-1251 Windows-1252 Windows-1253 Windows-1254 Windows-1255
  Windows-1256 Windows-1257 Windows-1258 Windows-874
  KOI8-R KOI8-U TIS-620 GB1988
  IBM437 IBM720 IBM737 IBM775 IBM852 IBM855 IBM857 IBM860 IBM861 IBM862 IBM863
  IBM864 IBM865 IBM866 IBM869 CP850 CP852 CP855
  macRoman macCentEuro macCroatian macCyrillic macGreek macIceland macRomania
  macThai macTurkish macUkraine
]

# The CJK legacy encodings, one codepoint per character (EUC-JIS-2004's two-codepoint
# rows are left out; UTF8-MAC's composition is not a table).  GB18030 keeps its two-byte
# codes here and its four-byte codes as ranges of a linear index (korb_gb18030_r).
MULTI = %w[Shift_JIS Windows-31J EUC-JP CP51932 eucJP-ms EUC-JIS-2004
           Big5 Big5-HKSCS Big5-UAO GBK GB2312 GB18030 EUC-KR CP949]

# Encodings that differ little from one another, as 256-entry pages both directions share (korb_db_pages):
# row[lead byte] -> page[trail byte] = codepoint, col[codepoint >> 8] -> page[codepoint & 0xFF] = code.
# The second name is the converter's other side: a mobile carrier's UTF-8, whose emoji are in the private use area.
PAGED = [%w[CP950 UTF-8], %w[CP951 UTF-8], %w[GB12345 UTF-8],
         %w[SJIS-DoCoMo UTF8-DoCoMo], %w[SJIS-KDDI UTF8-KDDI], %w[SJIS-SoftBank UTF8-SoftBank]]
# korb_tc.carrier; the order is that of struct korb_tc_emoji's to[] (0 = Unicode)
CARRIERS = %w[UTF-8 UTF8-DoCoMo UTF8-KDDI UTF8-SoftBank]
SCALARS = [0x80..0xD7FF, 0xE000..0xFFFF, 0x10000..0x10FFFF]

def cname(n) = n.gsub(/[^A-Za-z0-9]/, "_").upcase

def single_table(name)
  enc = Encoding.find(name)
  (0x80..0xFF).map do |b|
    s = b.chr(enc)
    if s.valid_encoding? && s.length == 1
      begin
        s.encode(Encoding::UTF_8).ord
      rescue StandardError
        0xFFFF
      end
    else
      0xFFFF
    end
  end
end

# Enumerate every codepoint that `enc` can represent, by asking CRuby to encode
# each Unicode scalar.  Slow but exact, and it runs once.
def multi_pairs(name)
  enc = Encoding.find(name)
  pairs = []
  ranges = [0x80..0xD7FF, 0xE000..0xFFFF, 0x10000..0x10FFFF]
  ranges.each do |r|
    r.each do |cp|
      s = begin
        [cp].pack("U")
      rescue StandardError
        next
      end
      b = begin
        s.encode(enc)
      rescue StandardError
        next
      end
      bytes = b.bytes
      next if bytes.size > 4
      v = 0
      bytes.each { |x| v = (v << 8) | x }
      pairs << [v, bytes.size, cp]
    end
  end
  pairs
end

# The decode direction on its own: every well-formed sequence CRuby maps to one
# character.  Encoding each codepoint finds only the preferred sequence, so the
# many-to-one rows (CP932's NEC-selected IBM extensions ED/EE, which decode like
# FA..FC) would be missing from the bytes -> codepoint table.
def decode_pairs(name)
  enc = Encoding.find(name)
  seqs = []
  if name =~ /\A(Shift_JIS|Windows-31J)\z/
    (0xA1..0xDF).each { |b| seqs << [b] }
    lead = (0x81..0x9F).to_a + (0xE0..0xFC).to_a
    trail = (0x40..0x7E).to_a + (0x80..0xFC).to_a
    lead.each { |a| trail.each { |b| seqs << [a, b] } }
  elsif name =~ /\A(EUC-JP|CP51932|eucJP-ms|EUC-JIS-2004)\z/
    (0xA1..0xDF).each { |b| seqs << [0x8E, b] }
    (0xA1..0xFE).each { |a| (0xA1..0xFE).each { |b| seqs << [a, b]; seqs << [0x8F, a, b] } }
  else                                               # Big5 / GBK / EUC-KR / CP949 family: two bytes
    (0x81..0xFE).each { |a| (0x40..0xFE).each { |b| seqs << [a, b] } }
  end
  seqs.filter_map do |bytes|
    str = bytes.pack("C*").force_encoding(enc)       # valid_encoding? or not: a Big5 converter takes more lead bytes than the String
    u = begin
      str.encode(Encoding::UTF_8)
    rescue StandardError
      next
    end
    next unless u.length == 1
    v = 0
    bytes.each { |x| v = (v << 8) | x }
    [v, bytes.size, u.ord]
  end
end

# [row, col] of page numbers; `pages` maps a page's content to its number
def paged_table(name, uni, pages)
  enc = Encoding.find(name)
  page = ->(vals) { pages[vals] ||= pages.size }
  row = (0x80..0xFF).map do |a|
    page.((0..0xFF).map do |b|
      s = [a, b].pack("CC").force_encoding(enc)
      cps = s.encode(uni).codepoints
      next 0xFFFF if cps.size != 1 || b < 0x40       # a single byte and an ASCII one
      cps[0] > 0xFFFE ? abort("#{name}: U+#{cps[0].to_s(16)} does not fit a page") : cps[0]
    rescue EncodingError
      0xFFFF
    end)
  end
  if name.start_with?("SJIS")                        # the only single bytes: JIS X 0201 katakana, by arithmetic in C
    (0xA1..0xDF).each { |b| [b].pack("C").force_encoding(enc).encode(uni).ord == 0xFF61 + b - 0xA1 or abort "#{name}: katakana" }
  end
  code = ->(cp) do
    b = [cp].pack("U").force_encoding(uni).encode(enc).bytes
    b.size > 2 ? abort("#{name}: #{b}") : b.inject(0) { |v, x| v << 8 | x }
  rescue EncodingError
    0xFFFF
  end
  col = (0..0xFF).map { |h| page.((0..0xFF).map { |l| h.between?(0xD8, 0xDF) || (h == 0 && l < 0x80) ? 0xFFFF : code.(h << 8 | l) }) }
  (0x10000..0x10FFFF).each { |cp| code.(cp) == 0xFFFF or abort "#{name}: U+#{cp.to_s(16)} does not fit a page" }
  [row, col]
end

# codepoint -> codepoints of the other CARRIERS ([] = undefined), for the codepoints a carrier rewrites
def emoji_table(from)
  SCALARS.flat_map(&:to_a).filter_map do |cp|
    s = [cp].pack("U").force_encoding(from)
    to = CARRIERS.map { |t| t == from ? [cp] : s.encode(t).codepoints rescue [] }
    [cp, to] unless to.all?([cp])
  end
end

puts "/* Generated by tools/gen_transcode.rb — do not edit. */"
puts "/* Source: CRuby #{RUBY_VERSION} encoding tables. */"
puts "#ifndef KORB_TRANSCODE_TABLES_H"
puts "#define KORB_TRANSCODE_TABLES_H 1"
puts

single_ok = []
SINGLE.each do |name|
  next unless Encoding.name_list.include?(name) || (Encoding.find(name) rescue nil)
  t = single_table(name)
  single_ok << name
  puts "static const uint16_t korb_sb_#{cname(name)}[128] = {"
  t.each_slice(8) { |row| puts "    " + row.map { |v| format("0x%04X", v) }.join(", ") + "," }
  puts "};"
end
puts

multi_ok = []
gb_ranges = nil
MULTI.each do |name|
  next unless (Encoding.find(name) rescue nil)
  pairs = multi_pairs(name)
  next if pairs.empty?
  if name == "GB18030"
    four = pairs.select { |_v, n, cp| n == 4 && cp <= 0xFFFF }
    pairs = pairs.reject { |_v, n, _cp| n == 4 }
    lin = ->(v) { b = [v].pack("N").bytes; (((b[0] - 0x81) * 10 + (b[1] - 0x30)) * 126 + (b[2] - 0x81)) * 10 + (b[3] - 0x30) }
    ranges = []
    four.sort_by { |_v, _n, cp| cp }.each do |v, _n, cp|
      i = lin.(v)
      if (r = ranges.last) && r[0] + r[2] == i && r[1] + r[2] == cp then r[2] += 1 else ranges << [i, cp, 1] end
    end
    gb_ranges = ranges
  end
  dec = decode_pairs(name)                           # what CRuby decodes to; of the pairs, those it can decode but were not tried there
  seen = dec.to_h { |v, n, _cp| [[v, n], true] }
  dec += pairs.reject do |v, n, _cp|
    seen[[v, n]] || ([v].pack("N").byteslice(4 - n, n).force_encoding(name).encode(Encoding::UTF_8); false)
  rescue EncodingError
    true                                             # one way: only encoded (Big5-UAO)
  end
  multi_ok << [name, dec.size, pairs.size]
  by_bytes = dec.sort_by { |v, n, _cp| [v, n] }
  by_cp    = pairs.sort_by { |_v, _n, cp| cp }
  puts "/* #{name}: #{pairs.size} mappings (#{dec.size} byte sequences) */"
  puts "static const struct korb_tc_pair korb_mb_#{cname(name)}_b[#{dec.size}] = {"
  by_bytes.each_slice(6) do |row|
    puts "    " + row.map { |v, n, cp| format("{0x%06X,%d,0x%05X}", v, n, cp) }.join(",") + ","
  end
  puts "};"
  puts "static const struct korb_tc_pair korb_mb_#{cname(name)}_c[#{pairs.size}] = {"
  by_cp.each_slice(6) do |row|
    puts "    " + row.map { |v, n, cp| format("{0x%06X,%d,0x%05X}", v, n, cp) }.join(",") + ","
  end
  puts "};"
end
puts

if gb_ranges
  puts "/* GB18030 four-byte codes in the BMP: {linear index, first codepoint, count} (both ascend) */"
  puts "static const struct korb_gb_range korb_gb18030_r[#{gb_ranges.size}] = {"
  gb_ranges.each_slice(6) { |row| puts "    " + row.map { |i, cp, n| format("{%d,0x%04X,%d}", i, cp, n) }.join(",") + "," }
  puts "};"
  puts
end
pages = { [0xFFFF] * 256 => 0 }
paged = PAGED.map { |name, uni| [name, uni, *paged_table(name, uni, pages)] }
puts "/* 0xFFFF = undefined; page 0 is all undefined */"
puts "static const uint16_t korb_db_pages[#{pages.size}][256] = {"
pages.each_key { |vals| puts "  {" + vals.map { |v| v == 0xFFFF ? "65535" : v.to_s }.join(",") + "}," }
puts "};"
paged.each do |name, _uni, row, col|
  puts "static const uint16_t korb_db_#{cname(name)}_row[128] = {#{row.join(",")}};"
  puts "static const uint16_t korb_db_#{cname(name)}_col[256] = {#{col.join(",")}};"
end
puts

puts "/* Emoji between #{CARRIERS.join(" / ")} (to[] in this order): 0 = undefined, KORB_EMOJI_SEQ | i = the two codepoints korb_emoji_seq[i] */"
seqs = {}
CARRIERS.each do |from|
  t = emoji_table(from)
  puts "static const struct korb_tc_emoji korb_emoji_#{cname(from)}[#{t.size}] = {"
  t.each_slice(4) do |r|
    puts "    " + r.map { |cp, to|
      v = to.map do |cps|
        case cps.size
        when 0 then "0"
        when 1 then format("0x%X", cps[0])
        when 2 then "KORB_EMOJI_SEQ|#{seqs[cps] ||= seqs.size}"
        else abort "emoji U+#{cp.to_s(16)}: #{cps}"
        end
      end
      format("{0x%X,{%s}}", cp, v.join(","))
    }.join(",") + ","
  end
  puts "};"
end
puts "static const uint32_t korb_emoji_seq[#{seqs.size}][2] = {#{seqs.keys.map { |a, b| format("{0x%X,0x%X}", a, b) }.join(",")}};"
puts "static const struct { const struct korb_tc_emoji *tab; uint32_t n; } korb_emoji_table[#{CARRIERS.size}] = {"
CARRIERS.each { |f| puts "    { korb_emoji_#{cname(f)}, sizeof korb_emoji_#{cname(f)} / sizeof korb_emoji_#{cname(f)}[0] }," }
puts "};"
puts

puts "static const struct korb_tc_sb_ent korb_tc_sb_table[] = {"
single_ok.each { |name| puts %(    { "#{name}", korb_sb_#{cname(name)} },) }
puts "    { NULL, NULL },"
puts "};"
puts "static const struct korb_tc_mb_ent korb_tc_mb_table[] = {"
multi_ok.each do |name, nb, n|
  puts %(    { "#{name}", korb_mb_#{cname(name)}_b, korb_mb_#{cname(name)}_c, #{nb}, #{n} },)
end
puts "    { NULL, NULL, NULL, 0, 0 },"
puts "};"
puts "static const struct korb_tc_db_ent korb_tc_db_table[] = {"
paged.each { |name, uni, _r, _c| puts %(    { "#{name}", korb_db_#{cname(name)}_row, korb_db_#{cname(name)}_col, #{CARRIERS.index(uni)} },) }
puts "    { NULL, NULL, NULL, 0 },"
puts "};"
puts
puts "#endif /* KORB_TRANSCODE_TABLES_H */"
