# String#scrub: one replacement per valid prefix of a broken character (Unicode D93b), the replacement
# checked like CRuby's str_compat_and_valid, and the block given the bad bytes in self's encoding.
def u(s) = s.dup.force_encoding("UTF-8")
def e(s) = s.dup.force_encoding("EUC-JP")
def t(tag) ; r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => x; puts "#{tag}: #{x.class}: #{x.message}"; end
t(1) { u("\x80\x80\x80").scrub }
t(2) { u("\xF4\x80\x80A").scrub }
t(3) { u("\x41\xC0\xAF\x41\xF4\x80\x80\x41").scrub }
t(4) { u("\x41\xE0\x9F\x80\x41").scrub }
t(5) { u("\x61\xF1\x80\x80\xE1\x80\xC2\x62\x80\x63\x80\xBF\x64").scrub }
t(6) { u("\xE3\x81\x82\xE3\x81").scrub(e("\xA4\xA2")) }
t(7) { u("\xE3\x81\x82\xE3\x81").scrub{e("\xA4\xA2")} }
t(8) { u("\xE3\x81\x82\xE3\x81\x82\xE3\x81").scrub(u("\x81")) }
t(9) { e("\xA4\xA2\xA4").scrub(e("\xA2\xAE")) }
t(10) { u("a\x81").scrub {|c| c} }
t(11) { e("\xA4\x41\xFF").scrub }
t(12) { "\x81\x41\x82".force_encoding("Shift_JIS").scrub }
