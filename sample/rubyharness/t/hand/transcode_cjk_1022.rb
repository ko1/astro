# CJK legacy converters added 2026-10-22: GBK / GB2312 / GB18030 (four-byte codes) / EUC-KR / CP949 / Big5-HKSCS /
# Big5-UAO / eucJP-ms / EUC-JIS-2004 / SJIS carriers, and the ISO-2022-JP replacement after a shift.

def t; p yield; rescue => e; puts "#{e.class}: #{e.message}"; end
s = "漢字テスト한국어"
%w[GBK GB18030 EUC-KR CP949 Big5-HKSCS Big5-UAO eucJP-ms EUC-JIS-2004 SJIS-KDDI GB2312].each do |enc|
  t { b = s.encode(enc, undef: :replace, replace: "?"); [enc, b.bytesize, b.encode("UTF-8")] }
end
t { "\u{20AC}\u{FFFE}\u{10000}\u{10FFFF}é".encode("GB18030").bytes.map { _1.to_s(16) } }
t { "\x81\x30\x81\x30\x90\x30\x81\x30\xE3\x32\x9A\x35".force_encoding("GB18030").encode("UTF-8").codepoints.map { _1.to_s(16) } }
t { "\x81\x30".force_encoding("GB18030").encode("UTF-8") }
t { "\x81\x30\xFF\x30".force_encoding("GB18030").encode("UTF-8") }
t { "\xA2\xB0".force_encoding("GB2312").encode("UTF-8") }
t { "\xA2\xB0".force_encoding("GB2312").encode("UTF-8", undef: :replace) }
t { "\xC7\xF8".force_encoding("EUC-KR").encode("UTF-8") }
t { "\x81\x41".force_encoding("CP949").encode("UTF-8") }
t { "あ\xFFい".force_encoding("EUC-JP").encode("ISO-2022-JP", invalid: :replace) }
t { "あ\u{1F600}い".encode("ISO-2022-JP", undef: :replace) }
t { ec = Encoding::Converter.new("UTF-8", "GB18030"); ec.convert("\u{10000}a") }
t { "abc".encode("GBK").valid_encoding? }
t { "\x81\x30\x81".force_encoding("GB18030").valid_encoding? }
