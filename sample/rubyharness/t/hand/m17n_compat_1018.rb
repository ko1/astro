# EUC-JP / Shift_JIS / GBK / GB18030 strings: tr/delete/squeeze/count by character (a trail byte is not ASCII),
# chop/chr/succ/ord/strip/casecmp/case mapping by character, s[str]/partition at character boundaries, Integer#chr and
# "%c" past 0x10FFFF, "%10s" width, "%p" encoding, inspect of GB18030, Encoding#to_s, String#scrub with block, dump/eval.
def e(s) = s.dup.force_encoding("EUC-JP")
def s(x) = x.dup.force_encoding("Windows-31J")
def u(x) = x.dup.force_encoding("UTF-8")
def b(x) = x.dup.force_encoding("ASCII-8BIT")
def t(tag); r = yield; r = [r.b, r.encoding.to_s] if r.is_a?(String); puts "#{tag}: #{r.inspect}"; rescue Exception => ex; puts "#{tag}: #{ex.class}: #{ex.message.b.inspect}"; end
t(:tr_trail) { s("\x81\x41").tr("A", "B") }
t(:tr_euc) { e("\xa3\xb0\xa3\xb1").tr(e("\xa3\xb1"), e("\xa3\xb2")) }
t(:tr_bin_euc) { b("a").tr(b("a"), e("\xA1\xA1")) }
t(:tr_sjis_range) { s("\xCF\xD0\xD1\xD2\xD3").tr(s("\xCF-\xD3"), s("\x83}-\x83\x82")) }
t(:tr_incompat) { b("a").tr(u("ࠡ"), b("\xA1\xA1")) }
t(:tr_sjis_bin) { s("a").tr(s("a"), b("\x80")) }
t(:delete_euc) { e("\xa1\xa2\xa1\xa3").delete(e("\xa1\xa3")) }
t(:delete_keeps) { e("ab").delete(u("あ")) }
t(:squeeze_euc) { e("\xa3\xb0\xa3\xb1\xa3\xb1\xa3\xb3").squeeze }
t(:count_trail) { s("\x98\x61").count("a") }
t(:count_empty_bad) { b("").count(e("\xA1")) }
t(:chop_gbk) { "\x81\x40".force_encoding("GBK").chop }
t(:chop_euctw) { "a\x8e\xa2\xa1\xa1".force_encoding("euc-tw").chop }
t(:chr_sjis) { s("\x81@x").chr }
t(:chr_bin) { b("\xC2\xA1").chr }
t(:chr_empty) { e("").chr }
t(:succ_euc) { e("\xA1\xFE").succ }
t(:succ_wrap) { e("\xFE\xFE").succ }
t(:succ_sjis_kana) { s("\xDF").succ }
t(:succ_usascii) { "\x7f".force_encoding("US-ASCII").succ }
t(:ord_bad) { e("\xA1").ord }
t(:strip_bad) { e("\xA1").strip }
t(:casecmp_sjis) { s("\x81\x41").casecmp(s("\x81\x61")) }
t(:downcase_euc) { e("A\xFE\xFE\xA3\xC1").downcase }
t(:aref_compat) { b("\xc2\xa1\xc2\xa2")[e("\xa1\xc2")] }
t(:aref_boundary) { e("\xc2\xa1\xc2\xa2")[e("\xa1\xc2")] }
t(:aset_compat) { x = e("\xa3\xb0\xa3\xb1"); x[u("\xb0\xa3")] = "foo"; x }
t(:aset_idx) { x = b("\x80"); x[5] = e("\xA1\xA1"); x }
t(:partition) { b("\x80").partition(e("\xA1\xA1")) }
t(:rpartition) { e("\xa1\xa2\xa1\xa2").rpartition(e("\xa2\xa1")) }
t(:insert_idx) { b("\x80").insert(2, e("\xA1\xA1")) }
t(:slice_enc) { b("").slice!(e("")).encoding }
t(:int_chr) { [0x8fa1a1.chr("EUC-JP"), 0x8430b830.chr("GB18030")].map(&:b) }
t(:int_chr_bad) { 0x11ffff.chr("UTF-8") }
t(:fmt_c) { [e("%c") % 0xc2a1, s("%c") % 0xc2, "%c" % e("\xa1\xa1"), u("%c") % e("\xc2\xa1")].map { |x| [x.b, x.encoding.to_s] } }
t(:fmt_width) { "%10s" % e("\xa1\xa1") }
t(:fmt_p) { (b("%p") % [u("é")]).encoding }
t(:gb18030_inspect) { "\x81\x30\x81\x30".force_encoding("GB18030").inspect }
t(:enc_to_s) { [Encoding::US_ASCII.to_s.encoding, Encoding::UTF_8.name.frozen?] }
t(:inspect_internal) { Encoding.default_internal = Encoding::EUC_JP; r = [e("\xB4\xC1")].inspect.encoding; Encoding.default_internal = nil; r }
t(:names_internal) { Encoding.default_internal = Encoding::EUC_JP; r = Encoding::EUC_JP.names.include?("internal"); Encoding.default_internal = nil; r }
t(:scrub_both) { u("a").scrub("?") { |c| c } }
t(:scrub_mod) { x = u("ab\xE3"); x.scrub { |_| x << "1234"; "?" } }
t(:dump_eval) { eval("# frozen-string-literal: true\n#{e("\xfe").dump}").encoding }
t(:interp_enc) { x = "a".force_encoding("US-ASCII"); "#{x}#{e("b")}".encoding }
t(:rpartition_broken) { e("\xA1\xA1").rpartition(e("\xA1")) }
t(:fmt_p_width) { ["%10p" % [u("\xC2\xA1")], "%-6p|" % [u("é")]] }
