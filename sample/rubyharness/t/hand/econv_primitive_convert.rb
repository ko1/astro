# The econv port (Converter): partial input, output limits, after_output, errinfo, putback,
# insert_output, decorators, and String#encode's exception fields (taken from the econv).
def t(tag)
  r = yield
  puts "#{tag}: #{r.inspect}"
rescue Exception => e
  puts "#{tag}: #{e.class}: #{e.message}"
end

def pc(ec, src, dst, off, len, opts = nil)
  r = opts ? ec.primitive_convert(src, dst, off, len, **opts) : ec.primitive_convert(src, dst, off, len)
  [r, dst.b, src.b, ec.primitive_errinfo]
end

ec = Encoding::Converter.new("UTF-8", "EUC-JP")
t(:dst_full) { pc(ec, +"aあb", +"", nil, 2) }
t(:dst_full2) { pc(ec, +"", +"", nil, 10) }
ec = Encoding::Converter.new("UTF-8", "EUC-JP")
t(:partial) { pc(ec, +"a\xE3", +"", nil, 10, partial_input: true) }
t(:partial2) { pc(ec, +"\x81\x82z", +"", nil, 10, partial_input: true) }
t(:finish) { pc(ec, +"", +"", nil, 10) }
ec = Encoding::Converter.new("UTF-8", "EUC-JP")
t(:after_output) { pc(ec, +"abc", +"", nil, 10, after_output: true) }
t(:after_output2) { pc(ec, +"bc", +"", nil, 10, after_output: true) }
ec = Encoding::Converter.new("EUC-JP", "UTF-8")
t(:invalid) { pc(ec, +"a\xA4zb", +"", nil, 10) }
t(:putback) { [ec.putback, ec.primitive_errinfo] }
t(:resume) { pc(ec, +"cd", +"", nil, 10) }
ec = Encoding::Converter.new("EUC-JP", "Shift_JIS")
t(:direct) { [ec.convpath, pc(ec, +"\xFF", +"", nil, 10)] }
ec = Encoding::Converter.new("UTF-16BE", "UTF-8")
t(:utf16_bad) { pc(ec, +"\xD8\x00\x00A", +"", nil, 10) }
t(:utf16_lone) { pc(Encoding::Converter.new("UTF-16BE", "UTF-8"), +"\xDC\x00\x00B", +"", nil, 10) }
ec = Encoding::Converter.new("UTF-8", "ISO-8859-1")
t(:undef) { pc(ec, +"aあb", +"", nil, 10) }
t(:last_error) { e = ec.last_error; [e.class, e.message, e.error_char, e.source_encoding_name, e.destination_encoding_name] }
ec = Encoding::Converter.new("UTF-8", "EUC-JP", undef: :replace)
t(:undef_replace) { [ec.replacement, ec.convert("aüb")] }
ec = Encoding::Converter.new("UTF-8", "US-ASCII", Encoding::Converter::UNDEF_HEX_CHARREF)
t(:hex_charref) { ec.convert("aあ\u{1F600}b") }
ec = Encoding::Converter.new("", "", universal_newline: true)
t(:universal) { [ec.convert("a\rb\r\nc\r"), ec.finish, ec.inspect] }
t(:crlf) { Encoding::Converter.new("UTF-8", "EUC-JP", crlf_newline: true).convert("a\nb") }
t(:xml_attr) { ec = Encoding::Converter.new("UTF-8", "EUC-JP", xml: :attr); [ec.convpath, ec.convert("<♥>&\"'"), ec.finish] }
t(:xml_text_utf16) { Encoding::Converter.new("UTF-8", "UTF-16BE", xml: :text).convpath }
ec = Encoding::Converter.new("", "")
t(:noconv_insert) { ec.insert_output("xyz"); pc(ec, +"abc", +"", nil, 20) }
ec = Encoding::Converter.new("UTF-8", "ISO-2022-JP")
t(:iso2022jp) { [ec.convpath, ec.convert("aあbい"), ec.finish] }
ec = Encoding::Converter.new("ISO-2022-JP", "UTF-8")
t(:iso2022jp_dec) { [ec.convert("a\e$B$\"\e(Bb"), ec.finish] }
t(:iso_invalid) { pc(Encoding::Converter.new("ISO-2022-JP", "UTF-8"), +"\e$B\n", +"", nil, 10) }
t(:convpath_arg) { Encoding::Converter.new(["universal_newline", ["EUC-JP", "UTF-8"], ["UTF-8", "UTF-16BE"]]).convpath }
t(:search) { Encoding::Converter.search_convpath("ISO-8859-1", "UTF-32BE", universal_newline: true) }
t(:not_found) { Encoding::Converter.new("UTF-8", "no-such-encoding") }
t(:asciicompat) { [Encoding::Converter.asciicompat_encoding("UTF-16BE"), Encoding::Converter.asciicompat_encoding("ISO-2022-JP"), Encoding::Converter.asciicompat_encoding("EUC-JP")] }
t(:output_region) { ec = Encoding::Converter.new("UTF-8", "EUC-JP"); d = +"b"; ec.primitive_convert(+"a", d, 0, 1, partial_input: true); d }
t(:offset_too_big) { Encoding::Converter.new("UTF-8", "EUC-JP").primitive_convert(+"a", +"b", 2, 1) }
t(:enc_invalid) { e = (begin; "abc\xA4def".encode("ISO-8859-1", "EUC-JP"); rescue => x; x; end); [e.class, e.message, e.source_encoding_name, e.destination_encoding_name, e.error_bytes, e.readagain_bytes, e.incomplete_input?] }
t(:enc_incomplete) { e = (begin; "abc\xA4".encode("ISO-8859-1", "EUC-JP"); rescue => x; x; end); [e.class, e.message, e.destination_encoding_name, e.incomplete_input?] }
t(:enc_undef) { e = (begin; "あ".encode("ISO-8859-1"); rescue => x; x; end); [e.class, e.message, e.error_char] }
t(:enc_win) { e = (begin; "\x81".force_encoding("Windows-1252").encode("UTF-8"); rescue => x; x; end); [e.class, e.message] }
t(:enc_xml) { "&う♥&\"'".encode("iso-2022-jp", xml: :text).b }
t(:enc_xml16) { "<>".encode("UTF-16LE").encode("UTF-16LE", xml: :text).encode("UTF-8") }
t(:enc_replace_units) { "\x61\xF1\x80\x80\xE1\x80\xC2\x62".encode("UTF-16BE", "UTF-8", invalid: :replace).b }
t(:enc_newline) { "A\nB\r\nC".encode("US-ASCII", newline: :universal) }
t(:enc_broken_repl) { "".encode("euc-jp", undef: :replace, replace: "\x80".force_encoding("euc-jp")) }
t(:enc_stateless) { "\e$B~~\e(B".force_encoding("iso-2022-jp").encode("stateless-ISO-2022-JP").encode("ISO-2022-JP").b }
t(:enc_iso_replace) { "\222\xA1x".encode("iso-2022-jp", "stateless-iso-2022-jp", invalid: :replace).b }
