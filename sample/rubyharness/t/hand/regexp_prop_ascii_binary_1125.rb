# US-ASCII / BINARY の正規表現でも \p{..} / \P{..} / \p{^..} が使える（ASCII の範囲だけに性質がある。test_regexp が 1360 行で SyntaxError になっていた、11/25）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message[0, 60]]; end)
src = ->(body) { "# coding: US-ASCII\n" + body }
t(1) { eval(src.("[/\\A\\p{Alpha}\\z/ =~ 'a', /\\A\\p{Alpha}\\z/ =~ 'z', /\\A\\p{Alpha}\\z/ =~ '.', /\\A\\p{Alpha}\\z/ =~ '']")) }
t(2) { eval(src.("[/\\A\\p{^Alpha}\\z/ =~ '.', /\\A\\p{^Alpha}\\z/ =~ '!', /\\A\\p{^Alpha}\\z/ =~ 'a', /\\A\\P{Alpha}\\z/ =~ '9']")) }
t(3) { eval(src.("['a1 b'.scan(/\\p{Digit}/), 'a1 b'.scan(/\\p{Alnum}/), 'a1 b'.scan(/\\p{Space}/), 'ab'.scan(/\\p{Upper}/), 'aB'.scan(/\\p{Upper}/)]")) }
t(4) { eval(src.("[/[\\p{Alpha}\\d]+/.match('--ab12--')[0], /[^\\p{Alpha}]+/.match('ab--cd')[0]]")) }
t(5) { [Regexp.new("\\A\\p{Alpha}\\z".b) =~ "c", Regexp.new("\\A\\p{Alpha}\\z".b) =~ "\xE9".b, Regexp.new("\\A\\P{Alpha}\\z".b) =~ "\xE9".b] }
t(6) { [Regexp.new("\\A\\p{Alpha}\\z".force_encoding("US-ASCII")) =~ "q", Regexp.new("\\A\\p{Digit}+\\z".force_encoding("US-ASCII")) =~ "123"] }
t(7) { [/\A\p{Alpha}\z/ =~ "a", /\A\p{Alpha}\z/ =~ "é", /\A\P{Alpha}\z/ =~ "é"] }   # UTF-8 は今までどおり Unicode
t(8) { eval(src.("/\\p{NoSuchProp}/")) }
# 監査（11/25）: US-ASCII / BINARY で存在するのは ASCII の名前だけ（Hiragana・Greek・L・Any ほかは RegexpError）、未知の名前の文言
us = ->(str) { str.dup.force_encoding("US-ASCII") }
bin = ->(str) { str.b }
%w[Alnum Alpha ascii BLANK Cntrl Digit Graph Lower Print Punct Space Upper XDigit Word alpha ^Alpha].each do |n|
  t([:ok, n]) { [Regexp.new(us.("\\p{#{n}}")).encoding.name, Regexp.new(bin.("\\p{#{n}}")).encoding.name] }
end
%w[Hiragana Greek Han Latin L Lu Any Emoji al_pha Letter Alpha_ Nosuch ^Nosuch].each do |n|
  t([:ng, n]) { Regexp.new(us.("\\p{#{n}}")) }
  t([:ngb, n]) { Regexp.new(bin.("\\P{#{n}}")) }
end
t(:unterminated) { Regexp.new(bin.("\\p{abc")) }
t(:unterminated0) { Regexp.new(bin.("\\p{")) }
t(:empty) { Regexp.new(bin.("\\p{}")) }
t(:caret2) { Regexp.new(bin.("\\p{^^Alpha}")) }
t(:class) { Regexp.new(bin.("[\\p{Alpha}\\d]")) =~ "5" }
t(:class_ng) { Regexp.new(bin.("[\\p{Hiragana}]")) }
t(:utf8_still) { [Regexp.new("\\p{Hiragana}") =~ "\u3042", Regexp.new("\\p{Nosuch}")] }
t(:literal_ng) { eval(src.("/\\p{Hiragana}/")) }
t(:u_escape_ok) { Regexp.new(us.("\\u3042\\p{Hiragana}")) =~ "\u3042" }
