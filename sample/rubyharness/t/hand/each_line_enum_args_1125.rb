# ブロック無しの String#each_line の引数の検査は Enumerator を回すときに（todo「each_line(1)」、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { e = "a\nb".each_line(1); p e.class; e.to_a }
t { e = "a\nb".each_line(1); e.size }
t { "a\nb".each_line(1) {} }
t { "a\nb".each_line(chomp: true).to_a }
t { "a\nb".each_line("b", 1) }
t { "a\nb".lines(1) }
t { e = "ab".each_char; e.size }
t { e = "a\nb".each_line(nil); e.to_a }
t { "ab".each_grapheme_cluster(1) }
t { "ab".each_line("a", chomp: 1).to_a }
t { "a\nb".each_line(1, 2, 3) .class }
t { "a\nb".each_line(1, 2, 3).first }
t { GC.start; e = "a\nb".each_line(1); GC.start; e.next }
t { "a\nb".each_line(chomp: true).with_index.to_a }
