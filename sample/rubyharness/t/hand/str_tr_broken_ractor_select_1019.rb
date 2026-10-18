# count / delete / squeeze on a broken multibyte receiver raise (CRuby's codepoint loop), whatever the argument;
# Ractor.select takes Ractors (ready once finished, with the value)
s = "\xC2".force_encoding("UTF-8"); e = "".force_encoding("ASCII-8BIT")
p [(s.count(e) rescue $!), (s.squeeze(e) rescue $!), (s.delete(e) rescue $!), (s.squeeze rescue $!), (s.dup.delete!("x") rescue $!),
   ("\xC2".b.count("") rescue $!), ("ab\xC2".force_encoding("EUC-JP").count("a") rescue $!), "".force_encoding("UTF-8").squeeze,
   "abあ".count("a"), "aabああ".squeeze, "abあ".delete("b")]
$VERBOSE = nil
rs = 3.times.map { |i| Ractor.new(i) { |x| sleep 0.01 * x; x * 10 } }
got = []
3.times { r, v = Ractor.select(*rs); rs.delete(r); got << v }
p got.sort
