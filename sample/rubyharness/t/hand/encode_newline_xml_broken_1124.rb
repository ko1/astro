# String#encode の newline: / xml: と壊れた入力（byte 単位で効き、同一符号化・ASCII 互換は壊れた byte を残す）: 868587dd18 と新しい master の両方で一致する case だけ。残りは trials/2026-11-21-koruby-todo-small/encode_newline_xml_broken_89f7ea.rb（11/24）
def t(l) = (begin; p(yield); rescue Exception => e; p [l, e.class, e.message]; end)
s = "<\0>\0\0\xD8".b
b = "a\r\nb\xFF"

t(1) { "\xD8\x00".dup.force_encoding("UTF-16LE").encode("UTF-8", invalid: :replace, newline: :universal) }
t(2) { "a\r\nb\xff".encode("UTF-16LE", "UTF-8", invalid: :replace, newline: :universal).bytes }
t(3) { "a\r\nb\xff".encode("UTF-8", "UTF-8", invalid: :replace, newline: :universal) }
t(4) { "a\r\nb\xff".encode("UTF-8", "UTF-8", invalid: :replace, newline: :crlf) }
t(5) { "a\nb\xff".encode(xml: :text, invalid: :replace) }
t(3) { s.encode("UTF-16LE", "UTF-16LE", invalid: :replace).bytes }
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
