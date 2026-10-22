# A Regexp literal in a Shift_JIS (or ISO-8859-*, KOI8-R...) source is fixed to that encoding, as CRuby does: it was
# pinned to Windows-31J (Shift_JIS) or left in UTF-8 (single-byte), so matching a string of the file's own encoding
# raised Encoding::CompatibilityError or never matched.
def ev(enc, code) = eval("# coding: #{enc}\n#{code}".b.force_encoding("UTF-8"))
s = "\x82\xA0".b
p ev("shift_jis", "r = /(#{s})\\1/; [r.encoding, r.source.encoding, r.options, r =~ \"x#{s}#{s}\", r.fixed_encoding?]")
p ev("shift_jis", "/#{s}/ == Regexp.new(\"#{s}\")"), ev("shift_jis", "/a/.encoding"), ev("shift_jis", "\"#{s}\" =~ /#{s}/")
l = "\xE0".b
p ev("iso-8859-1", "r = /#{l}+/i; [r.encoding, r =~ \"ab\\xC0#{l}\", $~[0].bytes]")
p ev("koi8-r", "/\\xC1/i.encoding"), ev("koi8-r", "/\xC1/i =~ \"\xE1\"".b)
begin; ev("shift_jis", "/#{s})/"); rescue SyntaxError => x; p x.class; end
