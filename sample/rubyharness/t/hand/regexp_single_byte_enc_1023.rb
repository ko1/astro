# A Regexp over a single-byte encoding (ISO-8859-*, KOI8-*, Windows-125x) matches in its decoded form: /i folds the
# encoding's own letters (ISO-8859-1 "\xE0" vs "\xC0", KOI8-R "\xC1" vs "\xE1"), a backref re-reads them, \xHH names a
# byte of that encoding, and offsets stay in bytes.
def e(s, enc) = s.b.force_encoding(enc)
l1 = "ISO-8859-1"
p Regexp.new(e("(\xE0)\\1", l1), Regexp::IGNORECASE) =~ e("x\xE0\xC0", l1)
p Regexp.new(e("\xE0", l1)) =~ e("\xC0", l1), Regexp.new(e("[\xE0-\xE5]+", l1)) =~ e("ab\xE2\xE3", l1)
m = Regexp.new(e("(\xE9+)(.)", l1)).match(e("caf\xE9\xE9!", l1))
p m.begin(0), m.end(1), m[2], m.pre_match.bytesize
k = "KOI8-R"
p Regexp.new(e("(\xC1)\\1", k), Regexp::IGNORECASE) =~ e("\xC1\xE1", k), Regexp.new(e("\\xC1", k), Regexp::IGNORECASE) =~ e("\xE1", k)
w = "Windows-1251"
p Regexp.new(e("^\xE0+$", w), Regexp::IGNORECASE) =~ e("\xC0\xE0", w), (Regexp.new(e("\\w+", w)) =~ e(" \xE0\xE1 ", w)).inspect
p e("\xC0\xE0z", w).gsub(Regexp.new(e("\xE0", w), Regexp::IGNORECASE), "-")
