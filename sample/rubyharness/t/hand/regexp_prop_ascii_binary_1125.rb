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
