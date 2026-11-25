# String#byterindex の stop が文字の途中なら IndexError（UTF-8 だけでなく CESU-8 / GB18030 / EUC-JP / UTF-16 も。test_cesu8、11/25）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message]; end)
g = ->(s) { s.b.force_encoding("GB18030") }
t(1) { (0..6).select { |i| g.("a\x81\x30\x81\x30b").byterindex(g.(""), i) rescue nil } }
t(2) { (0..6).select { |i| g.("a\x81\x30\x81\x30b").byteindex(g.(""), i) rescue nil } }
s = "a\u{10000}b".encode("cesu-8")
e = "".encode("cesu-8")
t(3) { (0..8).select { |i| s.byteindex(e, i) rescue nil } }
t(4) { (0..8).select { |i| s.byterindex(e, i) rescue nil } }
t(5) { (0..8).map { |i| (s.byterindex(e, i) rescue $!.class) } }
u = "aあb"
t(6) { (0..5).map { |i| (u.byterindex("", i) rescue $!.class) } }
t(7) { (0..5).map { |i| (u.byterindex("b", i) rescue $!.class) } }
j = "aあb".encode("euc-jp")
t(8) { (0..4).map { |i| (j.byterindex("".encode("euc-jp"), i) rescue $!.class) } }
w = "aあb".encode("utf-16le")
t(9) { (0..6).map { |i| (w.byterindex("".encode("utf-16le"), i) rescue $!.class) } }
t(10) { ["abc".byterindex("c", 2), "abc".byterindex("c", 1), "abc".byterindex("a", 0), "abc".byterindex("", 3), "abc".byterindex("", 4)] }
t(11) { [u.byterindex("b"), u.byterindex("a", -1), (u.byterindex("a", -3) rescue $!.class), (u.byterindex("a", -2) rescue $!.class)] }
