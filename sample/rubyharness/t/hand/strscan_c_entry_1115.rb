require "strscan"

# StringScanner#scan / #skip / #[] as methods: reflection, redefinition, super, and every kind of argument
s = StringScanner.new("foo bar 123 baz")
m = s.method(:scan)
p m.arity, m.owner, m.name, s.method(:skip).arity, s.method(:[]).arity, StringScanner.instance_method(:scan).owner
p s.respond_to?(:scan), s.respond_to?(:skip), s.respond_to?(:[]), StringScanner.public_method_defined?(:scan), StringScanner.instance_methods(false).include?(:skip)
p m.call(/\w+/), s.send(:skip, /\s+/), s.public_send(:scan, "bar"), s.__send__(:[], 0), s.method(:[]).call(0), s.method(:skip).unbind.bind(s).call(" ")
p((s.scan rescue $!.class), (s.scan(/a/, /b/) rescue $!.class), (s.skip rescue $!.class), (s[] rescue $!.class), (s[0, 1] rescue $!.class))
p((s.scan(nil) rescue $!.class), (s.scan(1) rescue $!.class), (s.skip(:a) rescue $!.class), (s.scan([]) rescue $!.class), s.pos)

# #[] with every index type
s = StringScanner.new("Fri Dec 12 1975")
p s.scan(/(?<wday>\w+) (?<month>\w+) (?<day>\d+)/), s[0], s[1], s[2], s[3], s[4], s[-1], s[-3], s[-4], s[-5]
p s["wday"], s[:month], s["day"], (s["nope"] rescue $!.class), (s[:nope] rescue $!.class), s[1.9], s[2r], (s[nil] rescue $!.class), (s[Object.new] rescue $!.class)
o = Object.new
def o.to_int = 2
p s[o]
p s.scan(/x/), s[0], s[1], (s["wday"] rescue $!.class), s.skip(" "), s[0], s[1], (s[:a] rescue $!.class), s.getch, s[0], s[-1], s[1]
s.unscan
p s[0], s.scan("1975"), s[0], s[1], s.scan(/(\d)?/), s[0], s[1], s.eos?

# a subclass: super, alias, redefinition, method_missing untouched
class Tok < StringScanner
  attr_reader :log
  def scan(pat)
    (@log ||= []) << pat.class
    super
  end
  alias_method :old_skip, :skip
  def skip(pat) = old_skip(pat).then { |n| n && -n }
  def [](i) = super(i).to_s.upcase
end
t = Tok.new("ab cd")
p t.scan(/\w+/), t.skip(" "), t.scan("cd"), t.log, t[0], t.eos?, t.log.size
p Tok.instance_method(:scan).owner, Tok.instance_method(:old_skip).owner, Tok.instance_method(:scan).super_method.owner, t.method(:old_skip).name

# reopening StringScanner itself
class StringScanner
  alias_method :orig_scan_for_test, :scan
  def scan(pat) = orig_scan_for_test(pat)&.reverse
end
s = StringScanner.new("abc def")
p s.scan(/\w+/), s.pos, s.matched, s.orig_scan_for_test(/\s/), s.scan("def"), s[0]
class StringScanner
  alias_method :scan, :orig_scan_for_test
  remove_method :orig_scan_for_test
end
s = StringScanner.new("abc def")
p s.scan(/\w+/), s.skip(/\s*/), s.scan(/(d)(e)/), s[1], s[2], (s.orig_scan_for_test(/x/) rescue $!.class)

# a singleton override, and define_method / instance_exec with the scanner
s = StringScanner.new("xyz")
def s.skip(pat) = super(pat).to_s
p s.skip("x"), s.skip(/q/), s.scan(/y/), s.instance_exec { scan("z") }, s.instance_exec { self[0] }
kl = Class.new(StringScanner) { define_method(:two) { |a, b| [scan(a), skip(b), self[0]] } }
p kl.new("abcd").two("ab", /c/), kl.new("abcd").two(/ab(?=c)/, "x")

# the slow paths still reach the Ruby code: anchors, to_str, unfrozen patterns, other encodings, fixed_anchor
s = StringScanner.new("line1\nline2\n")
p s.scan(/^line\d$/), s.skip(/\n/), s.scan(/\Aline2/), s[0], s.scan(/$/), s.skip(/\n\z/), s.eos?
s = StringScanner.new("ab\ncd", fixed_anchor: true)
p s.scan(/ab\n/), s.scan(/^cd/), s[0], s.fixed_anchor?
ts = Object.new
def ts.to_str = "wx"
s = StringScanner.new("wxyz".encode("UTF-16LE"))
p((s.scan(ts) rescue $!.class), (s.scan("w".encode("UTF-16LE"))), s.pos, (s.skip(/x/) rescue $!.class))
s = StringScanner.new("wxyz")
p s.scan(ts), s.skip(+"y"), s[0], s.scan(/#{"z"}/), s[0], s.eos?

# many scanners and patterns interleaved (shapes with and without the lazily added ivars)
a = StringScanner.new("1 2 3")
b = Tok.new("x y z")
c = StringScanner.new("")
r = []
5.times { r << a.scan(/\d/) << b.scan(/\w/) << c.scan(/\w/) << a.skip(" ") << b.skip(/ /) << c.skip("") << a[0] << c[0] }
p r, a.eos?, b.eos?, c.eos?, b.log.size
