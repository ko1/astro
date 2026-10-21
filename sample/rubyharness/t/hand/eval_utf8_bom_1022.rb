# coding: US-ASCII
# eval of a binary String that starts with a UTF-8 BOM parses as UTF-8 (__ENCODING__, literals), CRuby test_utf8_bom.
x = nil
eval "\xef\xbb\xbf x = __ENCODING__"
p x
p eval("\xef\xbb\xbf \"a\"").encoding
p((eval "\xef" rescue $!.class))
p eval("__ENCODING__".b)
