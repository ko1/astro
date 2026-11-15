# /n patterns over binary / other subjects (the encoding check), and gsub! / sub! with a block when nothing matches
$VERBOSE = nil
def t
  yield
rescue => e
  [e.class, e.message[0, 60]]
end

bin = "ab\xffc\\d".b
u8 = "abcdé"   # (koruby matches an ASCII /n pattern byte-wise over UTF-8: no multibyte character where `.` lands)
asc = "abc\\d".encode("US-ASCII")
pats = [/b./n, /\xff/n, /[\x80-\xff]/n, /b[^a]/n, /\\./n, /(?:\\[\\bfnrt"\/]|\\[\x20-\xff])/n, Regexp.new("b.".b, Regexp::NOENCODING), /é/, /b./u, /b./]
pats.each do |re|
  [bin, u8, asc, u8.b, "".b, "abc"].each do |s|
    p [re.source, s.encoding.to_s, t { re =~ s }, t { s.match?(re) }, t { s.scan(re) }, t { s.index(re) }, t { s.sub(re, "_") }]
  end
end

# gsub! / sub! with a block: no match = nil, the receiver untouched, $~ nil
"zz" =~ /z/
s = +"hello world"
p s.gsub!(/x+/) { |m| m.upcase }, s, $~
"zz" =~ /z/
p s.sub!(/x+/) { |m| m.upcase }, s, $~
p s.gsub!(/o/) { |m| m.upcase }, s, $~ && [$~[0], $~.pre_match]
p s.sub!(/l+/) { |m| "[#{m}]" }, s, $~ && [$~[0], $~.pre_match]
p s.gsub!(/(?<v>[aeiou])/) { $~[:v] * 2 }, s
p s.gsub!(/\z/) { "!" }, s, s.gsub!(/\A/) { "^" }, s, s.gsub!(//) { "" }, s
calls = 0
p s.gsub!(/q/) { calls += 1; "x" }, calls
p (+"").gsub!(/x/) { "y" }, (+"").gsub!(/\z/) { "y" }, (+"abc").gsub!(/b/) { nil }, (+"abc").gsub!(/b/) { 1 }

# errors come before the search, match or not
f = "abc".freeze
p((f.gsub!(/x/) { "y" } rescue $!.class), (f.sub!(/x/) { "y" } rescue $!.class), (f.gsub!(/b/) { "y" } rescue $!.class))
bad = +"ab\xffcd"
p((bad.gsub!(/x/) { "y" } rescue $!.class), (bad.gsub!(/c/) { "y" } rescue $!.class), bad.b.gsub!(/c/n) { "y" })
p((+"abc").gsub!(/x/n) { "y" }, (+"abé").gsub!(/x/n) { "y" }, ((+"abé").gsub!(/\xff/n) { "y" } rescue $!.class))
p((+"abc").gsub!("x") { "y" }, (+"abc").gsub!("b") { |m| m * 2 }, ((+"abc").gsub!(1) { "y" } rescue $!.class))

# the block changing the receiver, or raising / breaking out
s = +"aXbXc"
p((s.gsub!(/X/) { s << "!"; "-" } rescue $!.class), s)
s = +"aXbXc"
p (s.gsub!(/X/) { break 42 }), s, (s.gsub!(/q/) { break 42 }), (begin; s.gsub!(/X/) { raise "boom" }; rescue => e; e.message; end), s

# the same through a subclass and with a to_str pattern
class MyStr < String; end
o = Object.new
def o.to_str = "b"
ms = MyStr.new("abc")
p ms.gsub!(/x/) { "y" }, ms.gsub!(o) { "B" }, ms, ms.class

# the JSON parser's shape: an unescape pass over binary strings
re = %r{(?:\\[\\bfnrt"/]|(?:\\u(?:[A-Fa-f\d]{4}))+|\\[\x20-\xff])}n
["plain".b, "a\\nb".b, "\\u0041\\u0042".b, "x\\qy".b, "".b, "é".b, "tab\\there\\\\".b].each do |x|
  y = x.dup
  r = y.gsub!(re) { |c| c.getbyte(1) == 110 ? "\n" : c[1] }
  p [x, r, y, y.encoding.to_s, $~ && $~[0]]
end
