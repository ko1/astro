# Regexp encoding checks (w12min/A/05b-05c): /n (NOENCODING) rejects a \u escape >= 0x80 (CRuby), the other shapes already matched
def t(tag)
  puts "#{tag}: #{(yield).inspect}"
rescue Exception => e
  puts "#{tag}: #{e.class}"
end
t(:new_noenc) { Regexp.new("\\u00C0", Regexp::NOENCODING) }
t(:lit_n) { eval('/\u00C0/n') }
t(:mix1) { Regexp.new("\\u00C0\xFF".b) }
t(:mix2) { Regexp.new("\xFF\\u00C0".b) }
t(:lit_xff) { eval('/\xFF/') }
t(:p_alpha_bin) { r = Regexp.new("\\p{Alpha}".b); [r.encoding, r.fixed_encoding?, r =~ "a"] }
t(:fold) { [/À/i =~ "à", /à/i =~ "À"] }
t(:noenc_ascii) { Regexp.new("\\u0041", Regexp::NOENCODING) }
t(:noenc_brace) { Regexp.new("\\u{41 c0}", Regexp::NOENCODING) }
t(:noenc_brace_ascii) { Regexp.new("\\u{41 42}", Regexp::NOENCODING) }
t(:noenc_escaped) { Regexp.new("\\\\u00C0", Regexp::NOENCODING) }
t(:noenc_lit_ok) { eval('/A/n') }
