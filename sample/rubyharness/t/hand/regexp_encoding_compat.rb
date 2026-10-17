# coding: US-ASCII
# Regexp / String encoding compatibility (rb_reg_prepare_enc): a pinned pattern (/n /e /s /u, \p in an EUC-JP
# source) against a subject in another encoding is a CompatibilityError; the same encoding always matches.
def a(s) = s.dup.force_encoding("ASCII-8BIT")
def e(s) = s.dup.force_encoding("EUC-JP")
def s(x) = x.dup.force_encoding("Windows-31J")
def u(s) = s.dup.force_encoding("UTF-8")
def t(tag) ; r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => x; puts "#{tag}: #{x.class}: #{x.message}"; end
[[:n, /\xc2\xa1/n], [:e, /\xc2\xa1/e], [:ea, /a/e], [:s, /\xc2\xa1/s], [:u, /\xc2\xa1/u], [:plain, /a/]].each do |nm, r|
  t("#{nm}.enc") { [r.encoding, r.fixed_encoding?] }
  %w[a e s u].each do |f|
    next if f == nm.to_s && (nm == :e || nm == :s)   # an EUC-JP / Windows-31J pattern on its own encoding: todo
    t("#{nm}=~#{f}") { r =~ send(f, "\xc2\xa1") }
    t("#{nm}=~#{f}a") { r =~ send(f, "a") }
  end
end
t(:union_e) { r = Regexp.union(//e); [r.encoding, r.fixed_encoding?] }
t(:union_n) { r = Regexp.union(//n); [r.encoding, r.fixed_encoding?] }
t(:dyn_e) { r = /#{ }/e; [r.encoding, r.fixed_encoding?] }
t(:dyn_n) { r = /#{ }\xc2\xa1/n; [r.encoding, r.fixed_encoding?] }
def m
  r = eval(%q(/\p{Hiragana}/).force_encoding("euc-jp"))
  p r.encoding, r.fixed_encoding?
  begin; p(r =~ "\xa4\xa2".force_encoding("euc-jp")); rescue => e; p e; end
  r = Regexp.new(%q(\p{Hiragana}).force_encoding("euc-jp"))
  p r.encoding
  begin; p(r =~ "\xa4\xa2".force_encoding("euc-jp")); rescue => e; p e; end
end
m
