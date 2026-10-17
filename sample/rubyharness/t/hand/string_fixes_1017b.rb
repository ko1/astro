# String: frozen re-check after #to_str, []= arity, \k<name> errors, chomp boundaries / broken separator (2026-10-17)
s = +"ax"; o = Struct.new(:s).new(s); def o.to_str = (s.freeze; "a"); p((s.delete_prefix!(o) rescue $!.class))
s = +"xa"; o = Struct.new(:s).new(s); def o.to_str = (s.freeze; "a"); p((s.delete_suffix!(o) rescue $!.class))
s = +"ax"; o = Struct.new(:s).new(s); def o.to_str = (s.freeze; "x"); p((s.chomp!(o) rescue $!.class))
s = +"abc"; o = Object.new; o.define_singleton_method(:to_str) { s.freeze; "x" }; p((s.chomp!(o) rescue $!.class))
p((S = "a".freeze; "x".sub!(/x/) { "y" }))
o = Object.new; def o.to_str = "bar"; p "foobarbarbaz".byteindex(o); "x" =~ /x/; "foo".byteindex("o"); p $~
o = Object.new; def o.to_str = "x"; def o.<=>(x) = 2**100; p "foo" <=> o
p((begin; "foo"[1, 2, 3] = ""; rescue => e; e.class; end))
r = []; p((("abc " * 20).split(/ /) { |x| r << x; "abc ".replace("z") } rescue $!.class))
first, last = "!", "~"; count = 0; p first.upto(last) { |s| count += 1; s.replace(last) }, count
p "\xe3\x81\x82".chomp("\x82"), "\xe3\x81\x82".chomp("\x81\x82")
p "ab".sub("a") { $~ } rescue p $!
p((S = "abc".sub("b", '\k<oops>') rescue $!))
"xx" =~ /x/; "foo".byteindex(//, 0); p $~; "xx" =~ /x/; "foo".byteindex("o"); p $~.to_s
p "foobarbarbaz".byterindex(//, -100), "foo".byteindex(//, -4)
p(("abc".sub(/b/, %q(\k<oops>)) rescue $!), ("abc".gsub("b", %q(\k<oops>)) rescue $!), ("abc".sub(/(?<x>b)/, %q(\k<x>\k<x>))), ("abc".sub(/b/, %q(\k<)) rescue $!), ("abc".sub(/b/, %q(\k<x)) rescue $!), "abc".sub(/(?<x>b)|(?<y>z)/, %q([\k<y>])), "ab".gsub(/b/, %q(\k)))
p "aあ".chomp("あ"), "xab".chomp("b"), "\xE3\x81\x82\xE3".chomp("\xE3"), "abc".encode("UTF-16LE").chomp("c".encode("UTF-16LE")), "ab".chomp!("b"), "a\xff".b.chomp("\xff".b), "x\xff".chomp("\xff")
