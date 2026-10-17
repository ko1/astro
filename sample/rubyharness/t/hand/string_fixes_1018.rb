# String: <=> with a non-Fixnum #<=> result, chomp arity, split/sub! block modifying self, frozen ivar set on builtin subclasses, match delegation, mid-char separator hits, truncated grapheme tail, tr family on UTF-16/32 (2026-10-18)
def t(tag)
  r = yield
  puts "#{tag}: #{r.inspect}"
rescue Exception => e
  puts "#{tag}: #{e.class}: #{e.message}"
end
o = Object.new
def o.to_str; "bar"; end
class << o; remove_method :to_str; end
def o.<=>(x); 1; end
t(:cmp1) { "foo" <=> o }
class << o; remove_method :<=>; end
def o.<=>(x); 2**100; end
t(:cmp2) { "foo" <=> o }
t(:cmp3) { o2 = Object.new; def o2.<=>(x) = -(2**100); "foo" <=> o2 }
t(:lines32) { s = "AB".force_encoding(Encoding::UTF_32LE); sep = "B".force_encoding(Encoding::UTF_32LE); s.lines(sep).to_a }
t(:chomp2) { String.new.chomp!("", "") }
t(:split_mod) { s = "abc " * 20; 10.times { s.split { s.prepend("xxx" * 100) } }; :ok }
class StringWithIVSet < String; def set_iv = @foo = 1; end
t(:ivfrozen) { str = StringWithIVSet.new.freeze; str.dup.set_iv; str.set_iv }
t(:sub_frozen) { s = +""; s.sub!(/\A/) { s.freeze; "zzz" } }
t(:sub_replace) { s = +""; s.sub!(/\A/) { s.replace "z" * 2000; "zzz" } }
t(:byteindex_md) { "x" =~ /x/; "foobar".byteindex("bar"); $~ }
t(:match_m) { o = Class.new(Regexp) { def match(x, y, z) = x + y + z }.new('foo'); "foo".match(o, "bar", "baz") }
t(:hash0) { "a".hash != "a\0".hash }
t(:hash_e) { "".hash == "".encode(Encoding::UTF_32BE).hash }
class A < Array; def set_iv = @foo = 1; end
class H < Hash; def set_iv = @foo = 1; end
class S2 < String; def set_iv = @foo = 1; end
[S2.new.freeze, A.new.freeze, H.new.freeze, "x".freeze, [].freeze].each { |o| p((o.set_iv rescue $!)) rescue p((o.instance_variable_set(:@a, 1) rescue $!)) }
s = S2.new.freeze; p((s.instance_variable_set(:@a, 1) rescue $!))
d = S2.new.freeze.dup; p d.frozen?, (d.set_iv rescue $!)
s = S2.new.freeze; s.dup.set_iv; p((s.set_iv rescue $!))
s="\x95\x5cX\x5cabc".force_encoding("Shift_JIS"); p s.lines("\x5c"), s.each_line("\x5c").to_a, s.lines("\x5c", chomp: true)
s = "AB".force_encoding(Encoding::UTF_32LE); sep = "B".force_encoding(Encoding::UTF_32LE); p s.lines(sep), s.each_line(sep).to_a
p "あいうい".lines("い"), "a\nb\n".lines, "a\r\nb".lines(chomp: true), "a\n\n\nb".lines("")
u = "a\nb".encode("UTF-16LE"); p u.lines.map { _1.encode("UTF-8") }
p "a\xe3\x81b".grapheme_clusters, "a\xe3\x81".grapheme_clusters, "\xe3".grapheme_clusters, "안녕".byteslice(0, 4).grapheme_clusters, "a\xff".grapheme_clusters, "a\xe0\x80".grapheme_clusters, "a\xe0\xa0".grapheme_clusters
str, range, star = %w[b a-z *].map { |s| s.encode("utf-16le") }; p str.tr(range, star).encode("utf-8"), "abc".encode("utf-16be").delete("b".encode("utf-16be")).encode("utf-8"), "abc".encode("utf-16be").count("a-b".encode("utf-16be")), "aabbc".encode("utf-16le").squeeze.encode("utf-8"), "abc".encode("utf-32le").tr_s("a-c".encode("utf-32le"), "x".encode("utf-32le")).encode("utf-8")
x = "abc".encode("utf-16le"); p x.tr!("b".encode("utf-16le"), "z".encode("utf-16le")).encode("utf-8"), x.encoding, (("a".encode("utf-16le").tr("a","b")) rescue $!), ("ab".encode("utf-16le").freeze.tr!("x".encode("utf-16le"),"y".encode("utf-16le")) rescue $!)
s="\x95\x5cX\x5cabc".force_encoding("Shift_JIS"); p s.split("\x5c"), s.split("\x5c", 2), "a".match(/a/, 0), ("a".match rescue $!), ("a".match(/a/,0,1) rescue $!)
