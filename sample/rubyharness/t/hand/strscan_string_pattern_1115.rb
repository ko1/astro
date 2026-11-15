require "strscan"

# StringScanner#scan / #skip / with a String pattern (memcmp at the cursor) and the match state after it
def st(s)
  [s.pos, s.charpos, s.matched, s.matched?, s.matched_size, s.pre_match, s.post_match, s[0], s[1], s.size, s.captures, s.eos?]
end

s = StringScanner.new("{\"a\": [true, false, null]}")
p s.skip("{"), st(s)
p s.skip("{"), st(s)
p s.scan("\"a\""), st(s)
p s.skip(": "), st(s)
p s.scan("["), st(s)
p s.skip("false"), st(s)
p s.skip("true"), st(s)
p s.scan(""), st(s)
p s.skip(""), st(s)
p s.skip(/,\s*/), st(s)
p s.scan("false, null]}x"), st(s)
p s.scan("false, null]}"), st(s)
p s.scan("x"), st(s)
p s.skip(""), st(s)
s.unscan rescue p $!.class
p st(s)

# the result is a fresh String each time; mutating it leaves the scanner alone
s = StringScanner.new("abcabc")
r = s.scan("abc")
r << "ZZ"
p r, s.matched, s.pre_match, s.post_match, s.pos
m = s.matched
m << "!"
s[0] << "?"
p s.matched, s.scan("abc"), s.matched, s.pos
s.unscan
p s.pos, s.matched, s.skip("abc"), s.pos

# an unfrozen pattern, mutated between calls
pat = +"ab"
s = StringScanner.new("ababcab")
p s.skip(pat)
pat << "c"
p s.skip(pat), s.pos, s.skip("ab"), s.eos?

# multibyte: the cursor is in bytes, charpos in characters
s = StringScanner.new("日本語のテキスト")
p s.scan("日本"), st(s)
p s.skip("語"), st(s)
p s.scan("の".b), st(s) rescue p $!.class
p s.skip("の"), s.scan("テ"), s.pos, s.charpos, s.matched.encoding, s.rest
s.pos = 1
p s.scan("\x97"), s.pos rescue p $!.class
p s.scan("\x97".b), s.pos rescue p $!.class

# binary subject, ASCII and non-ASCII patterns
s = StringScanner.new("\xff\xfeab\x00".b)
p s.scan("\xff".b), s.matched.encoding, s.pos
p s.skip("\xFE".b), s.scan("ab"), s.matched.encoding, s.pos, s.charpos
p s.scan("é"), s.pos rescue p $!.class
p s.scan("\x00"), s.eos?

# encodings: US-ASCII subject, a pattern in another encoding
s = StringScanner.new("abc".encode("US-ASCII"))
p s.scan("a"), s.matched.encoding, s.scan("b".encode("UTF-16LE")) rescue p $!.class
s = StringScanner.new("abc".encode("UTF-16LE"))
p s.scan("a".encode("UTF-16LE")), s.pos, (s.scan("b") rescue $!.class)
s = StringScanner.new("\xa4\xa2".dup.force_encoding("EUC-JP"))
p s.scan("\xa4\xa2".dup.force_encoding("EUC-JP")), s.pos, s.matched.encoding

# a broken subject does not raise for a String pattern
s = StringScanner.new("\xffabc")
p s.skip("\xff"), s.scan("abc"), s.pos

# String-like and wrong arguments
o = Object.new
def o.to_str = "ab"
s = StringScanner.new("abab")
p s.scan(o), s.pos
p((s.scan(1) rescue $!.class), (s.skip(nil) rescue $!.class), (s.scan(:ab) rescue $!.class))

# a subclass of String as the pattern, a subclassed scanner
class MyS < String; end
p s.scan(MyS.new("ab")), s.pos, s.eos?
class Sub < StringScanner
  def initialize(x) = super
  def go = [skip("["), skip("["), scan("x"), skip("]"), eos?, matched]
end
p Sub.new("[x]").go

# string= / reset / terminate / concat between scans
s = StringScanner.new("ab")
p s.getch, (s.matched << "!"), s.matched, s[0], s.pre_match, s.post_match
s.reset
p s.scan("ab"), s.scan("c")
s << "cd"
p s.scan("c"), s.pos
s.string = "xyz"
p s.matched, s.scan("xy"), s.pos
s.reset
p s.matched, s.skip("x"), s.pos
s.terminate
p s.matched, s.scan("z"), s.skip(""), s.pos

# $~ is not touched by the scanner's String pattern
"zz" =~ /z/
s = StringScanner.new("ab")
s.scan("a")
p $~ && $~[0]
s.scan("x")
p $~ && $~[0]

# check / match? / scan_until / exist? with Strings still agree
s = StringScanner.new("foo bar baz")
p s.check("foo"), s.pos, s.match?("foo"), s.pos, s.scan_until("bar"), s.pos, s.exist?("baz"), s.pos, s.check_until("z"), s.skip_until("a"), s.pos
p s.scan_full("z", false, true), s.pos, s.scan_full("z", true, false), s.pos, s.values_at(0, 1)
