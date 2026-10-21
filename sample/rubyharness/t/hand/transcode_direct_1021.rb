# EUC-JP <-> Shift_JIS by the JIS arithmetic (unassigned rows too), CESU-8, CP50220's kana, the BOM converters,
# ISO-2022-JP's invalid SO / unknown ESC, encode() with no argument, and a fallback that edits the source.
%w[a9a1 b0a1 f5a1 fda1 fefe 8ea1 8ee0 8fa1a1 41].each { |h| s = [h].pack("H*").force_encoding("EUC-JP"); r = (s.encode("Shift_JIS").unpack1("H*") rescue [$!.class, $!.message, $!.error_char.inspect]); puts "#{h} -> #{r}" }
%w[eb40 ef40 effc f040 8540 a1 df 8e].each { |h| s = [h].pack("H*").force_encoding("Shift_JIS"); r = (s.encode("EUC-JP").unpack1("H*") rescue [$!.class, $!.message]); puts "sj #{h} -> #{r}" }
p "\xf0\x40".encode("EUC-JP", "Shift_JIS", undef: :replace), "\x8e\xe0".encode("Shift_JIS", "EUC-JP", undef: :replace, replace: "*")

utf8 = "\u{10000} \u{10FFFF} aü"
cesu = utf8.encode("CESU-8")
p cesu.b, cesu.encode("UTF-8") == utf8

p "\xA1\xDF".encode("cp50220", "sjis").b, "\xB6\xDE\xCA\xDF\xB1".encode("cp50220", "sjis").b, "\e(I!_\e(B".encode("sjis", "cp50220").b
ec = Encoding::Converter.new("CP51932", "CP50220")
src = "\x8E\xB6\x8E\xE0"; dst = "\0" * 64
p ec.primitive_convert(src, dst, 0, 8), dst.bytesize, ec.primitive_convert(src, dst, 8, 8), dst.b

ec = Encoding::Converter.new("UTF-8", "UTF-16")
src = "\u{1F600}"; dst = "\0" * 64
p ec.primitive_convert(src, dst, 0, 4), dst.bytesize, ec.primitive_convert(src, dst, 4, 4), dst.b
p Encoding::Converter.new("UTF-16", "UTF-8").convert("\xFF\xFEA\x00B\x00".b)
p Encoding::Converter.new("UTF-32", "UTF-8").convert("\x00\x00\xFE\xFF\x00\x00\x30\x42".b)

["\x1b(A", "\x0e", "\x1b$(Dd!\x1b(B"].each { |x| p((x.encode("UTF-8", "ISO-2022-JP") rescue $!.class)) }

Encoding.default_internal = "EUC-JP"
p "\xE3\x81\x82\x81".force_encoding("UTF-8").encode.b
Encoding.default_internal = nil

s = "あ" * 10
p((s.encode("US-ASCII", fallback: proc { s.clear; "?" }) rescue [$!.class, $!.message]))
