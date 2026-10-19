# rb_reg_preprocess checks: literal / Regexp.new / dynamic pieces, Regexp#to_s encoding, union pinning
def t(label)
  r = yield
  p [label, r]
rescue Exception => ex
  p [label, ex.class, ex.message.sub(/\A\(eval at [^)]*\):\d+: /, "").lines.first.chomp.sub(/: \/.*/m, "")]
end
e = ->(x) { x.dup.force_encoding("euc-jp") }
sj = ->(x) { x.dup.force_encoding("windows-31j") }
a = ->(x) { x.dup.force_encoding("ascii-8bit") }

t(:oct_high) { eval('/\377/') }
t(:short_e) { eval('/\xc2#{ }/e') }
t(:short_e2) { eval('/#{ }\xc2/e') }
t(:short_s) { eval('/\x81#{ }/s') }
t(:mixed_bin) { eval(a.(%{/\xc2\xa1\\u{6666}/})) }
t(:mixed_euc) { eval(e.(%{/\\u{6666}\xc2\xa1/})) }
t(:mixed_utf8) { eval(%{/\xc2\xa1\\u{6666}/}).source }
t(:new_ff) { Regexp.new('\xff') }
t(:new_c2) { Regexp.new('\xc2') }
t(:new_ok) { Regexp.new('\xc2\xa1').options }
t(:new_bin) { Regexp.new("\xc2\xa1".b).options }
t(:new_prop) { Regexp.new("\\p{Alpha}".b).options }
t(:new_plain) { Regexp.new("a").options }
t(:pieces) { s1, s2 = e.('\xc2'), e.('\xa1'); /#{s1}#{s2}/ }
t(:pieces_ok) { s1 = e.('\xc2\xa1'); /#{s1}/.encoding }
t(:embed) { r = eval(e.("/\xc2\xa1/")); eval(sj.("/\xc2\xa1\#{r}/s")) }
t(:embed2) { r = /\xc2\xa1/e; eval(sj.("/\#{r}\xc2\xa1/s")) }
t(:embed_pp) { r1 = /\xa4\xa2/e; /#{r1}/.source.include?(r1.source) }
t(:n_nonascii) { s = "あ"; /#{s}/n }
t(:to_s_enc) { [/\xa4\xa2/e.to_s.encoding, /a/.to_s.encoding, /あ/.to_s.encoding, /a/n.to_s.encoding, /\xff/n.to_s.encoding] }
t(:union_bin) { Regexp.union(a.("\xc2\xa1")) =~ "\xc2\xa1" }
t(:union_euc) { Regexp.union(e.("\xc2\xa1")).encoding }
t(:sprintf16) { sprintf("%p".encode("UTF-16LE"), nil) }
t(:x_comment) { /a # \xff
  /x.source.size }
t(:hash_comment) { /(?#\xff)a/ =~ "a" }
t(:union_ascii_e) { [Regexp.union(/abc/e, /def/e).encoding, Regexp.union(/abc/n, /def/n).encoding] }
t(:str_hash_enc) { h1, h2 = ["\x80", "\x81"].map { |c| c.b.hash ^ c.hash }; [h1 != h2, "a".b.hash == "a".hash, {"\x80".b => 1}["\x80"]] }
