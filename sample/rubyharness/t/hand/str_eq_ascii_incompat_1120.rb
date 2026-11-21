# String#== across encodings: an ASCII-incompatible one (UTF-16/32) is never equal to another encoding's String, even with the same bytes
u16 = "a\0".dup.force_encoding("UTF-16LE")
p u16 == "a\0", "a\0" == u16, u16 != "a\0", [u16] == ["a\0"], { u16 => 1 }.key?("a\0")
p "ab".dup.force_encoding("UTF-16LE") == "ab".dup.force_encoding("UTF-16BE")
p "abcd".dup.force_encoding("UTF-32LE") == "abcd".b, u16 == u16.dup, u16.eql?("a\0"), u16.send(:==, "a\0")
p "abc".dup.force_encoding("EUC-JP") == "abc", "abc".dup.force_encoding("Shift_JIS") == "abc".dup.force_encoding("EUC-JP")
p "\xA4\xA2".dup.force_encoding("EUC-JP") == "\xA4\xA2".b, "abc".dup.force_encoding("ISO-2022-JP") == "abc"
p "abc".dup.force_encoding("Windows-1252") == "abc", "\xE9".dup.force_encoding("ISO-8859-1") == "\xE9".b
p %w[UTF-16LE UTF-16BE UTF-32LE UTF-32BE EUC-JP Shift_JIS ISO-8859-1 Windows-31J].map { |e| "x".encode(e).encoding.ascii_compatible? }
p "x".encode("UTF-16LE").ascii_only?, "x".encode("EUC-JP").ascii_only?
p ("a".encode("UTF-16LE") + "b".encode("UTF-16LE")).bytes, ("a".encode("UTF-16LE") + "b" rescue $!.class)
p Encoding.name_list.size > 100, "z".force_encoding("UTF-7").encoding.ascii_compatible? rescue p $!.class
p "".force_encoding("UTF-16LE") == "", "".force_encoding("ISO-2022-JP") == "".b, ["".encode("UTF-32BE")] == [""], "".force_encoding("UTF-16LE").eql?("")
