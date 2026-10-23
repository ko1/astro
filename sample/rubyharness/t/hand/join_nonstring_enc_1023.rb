# encoding: UTF-8
# Array#join converts a Regexp / Hash / Range / exception element through its #to_s (rb_obj_as_string), so the text's
# encoding takes part: [/é/, /a/].join was US-ASCII with UTF-8 bytes in it, and Regexp.new of it raised
# "invalid multibyte character" (stringex's CURRENCIES_SUPPORTED).
p [/é/, /a/].join("|").encoding, [/a/, /é/].join.encoding, [/é/].join.valid_encoding?
p Regexp.new([/¤/, /\$/, /€/].join("|")) =~ "x€"
p [{k: "é"}, 1].join("-"), [{k: "é"}].join.encoding, [("a".."é")].join.encoding, [RuntimeError.new("é")].join.encoding
S = Struct.new(:x)
p [S.new("é")].join.encoding, [1, 2.5, 2**70, nil, :é].join(",")
class Hash; def to_s = "H"; end
p [{a: 1}, {b: 2}].join("+")
