# String#encode の newline: / xml: と invalid: :replace: 壊れた入力でも byte 単位で効き、同一符号化・ASCII 互換は壊れた byte を残す（test_transcode の newline_option_with_invalid_* ほか、11/24。基準 CRuby は 89f7ea9a17 以降）
def t(l) = (begin; p(yield); rescue Exception => e; p [l, e.class, e.message]; end)
s = "<\0>\0\0\xD8".b
b = "a\r\nb\xFF"
t(1) { "\xD8\x00".dup.force_encoding("UTF-16LE").encode("UTF-8", invalid: :replace, newline: :universal) }
t(2) { "a\r\nb\xff".encode("UTF-16LE", "UTF-8", invalid: :replace, newline: :universal).bytes }
t(3) { "a\r\nb\xff".encode("UTF-8", "UTF-8", invalid: :replace, newline: :universal) }
t(4) { "a\r\nb\xff".encode("UTF-8", "UTF-8", invalid: :replace, newline: :crlf) }
t(5) { "a\nb\xff".encode(xml: :text, invalid: :replace) }
t(6) { "\x00\xD8".dup.force_encoding("UTF-16LE").encode("UTF-16LE", "UTF-16LE", invalid: :replace, newline: :universal).bytes }
t(1) { s.encode("UTF-16LE", "UTF-16LE", xml: :text, invalid: :replace).bytes }
t(2) { s.encode("UTF-16LE", "UTF-16LE", xml: :text).bytes }
t(3) { s.encode("UTF-16LE", "UTF-16LE", invalid: :replace).bytes }
t(4) { s.encode("UTF-16LE", "UTF-16LE", universal_newline: true, invalid: :replace).bytes }
t(5) { "<\0>\0\0\xD8\0\0".b.encode("UTF-16LE", "UTF-16LE", xml: :text, invalid: :replace).bytes }
t(6) { "\xE1\r\xC3".force_encoding("UTF-8").encode("UTF-16LE", invalid: :replace, universal_newline: true).bytes }
t(7) { "\xE1\r\xC3".force_encoding("UTF-8").encode("UTF-32BE", invalid: :replace, lf_newline: true).bytes }
t(8) { "a\xE1\r\nb\xC3".force_encoding("UTF-8").encode("UTF-16LE", invalid: :replace, universal_newline: true).bytes }
t(9) { "a\r\n".encode("UTF-16LE").b.force_encoding("UTF-16LE").encode("UTF-8", universal_newline: true) }
t(1) { b.encode(invalid: :replace) }
t(2) { b.encode(invalid: :replace, newline: :universal) }
t(3) { b.encode(invalid: :replace, xml: :text) }
t(4) { b.encode(invalid: :replace, xml: :attr) }
t(5) { b.encode("UTF-8", invalid: :replace) }
t(6) { b.encode("UTF-8", invalid: :replace, crlf_newline: true) }
t(7) { b.encode("UTF-8", "UTF-8", invalid: :replace, xml: :text) }
t(8) { b.dup.force_encoding("EUC-JP").encode("EUC-JP", invalid: :replace, xml: :text) }
t(9) { b.dup.force_encoding("Windows-31J").encode("Windows-31J", "Windows-31J", invalid: :replace, cr_newline: true) }
t(10) { "a\xFF".encode("UTF-8", "UTF-8", xml: :text) }
w = ("a\r\nb".encode("UTF-16LE").b + "\x00\xd8".b).force_encoding("UTF-16LE")
t(:w_univ) { w.encode("UTF-16LE", universal_newline: true).bytes }
t(:w_crlf) { w.encode("UTF-16LE", crlf_newline: true).bytes }
t(:w_odd) { ("a\nb".encode("UTF-16LE").b + "\x00".b).force_encoding("UTF-16LE").encode("UTF-16LE", crlf_newline: true).bytes }
t(:w32) { ("a\r\nb".encode("UTF-32BE").b + "\x00\x00\xd8".b).force_encoding("UTF-32BE").encode("UTF-32BE", universal_newline: true).bytes }
t(:w_replace) { w.encode("UTF-16LE", universal_newline: true, invalid: :replace).bytes }
t(:w_xml) { w.encode("UTF-16LE", xml: :text).bytes }
t(:w_valid) { "a\r\nb".encode("UTF-16LE").encode("UTF-16LE", universal_newline: true).bytes }
