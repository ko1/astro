# Differences CRuby's test/ruby found (2026-10-17): Data (no Data.new, member checks, keyword errors, dup frozen,
# inspect of non-identifier members, a NUL in a member name), Integer (-2**62 div / divmod -1, a huge negative bit
# offset), pack / unpack "U" (Bignum range, the 5 / 6-byte forms, malformed input)
def t
  r = yield
  p r
rescue Exception => e
  puts "#{e.class}: #{e.message}"
end

t { Data.new }
t { Data.define(0) }
t { Data.define(:x=) }
t { Data.define(:x, :x) }
t { Data.define(:foo, "foo") }
t { Data.define(:foo, keyword_init: true) }
D = Data.define(:foo, :bar)
s = D.new(foo: 1, bar: 2)
t { [D.respond_to?(:define), Data.respond_to?(:new), D.respond_to?(:new)] }
t { D.define }
t { D.new(x: 1, y: 2) }
t { D.new(foo: 1, bar: 2, baz: 3) }
t { D.new(foo: 1, baz: 3) }
t { D.new(foo: 1, bar: 2, baz: 3, q: 4) }
t { s.with(foo: 1, bar: 2, baz: 3, quux: 4) }
t { s.with(baz: 1) }
t { D.new(1, 2, 3) }
t { D.new(1) }
t { [s.dup.frozen?, s.clone.frozen?, s.dup == s] }
class E < D; end
t { [E.new(3, 4), D[5, 6]] }
t { Data.define(:b?, :@a, :Ab, :"résumé", :_x, :"a b", :"a\0").new(1, 2, 3, 4, 5, 6, 7) }
t { Struct.new(:b?, :@a).new(1, 2) }
t { Data.define(:"a\0").new(1).send(:"a\0") }

m = -2**62
t { [m.div(-1), m.divmod(-1), m / -1, m % -1, (m.div(-1)).class] }
b = 2**200
t { [b[-(2**62 + 2)], b[-3, 2], b[-3, 4], (-b)[-3, 4], 5[-3, 4], (-5)[-2, 4], b[-1], b[-3..1]] }

t { [0x7f, 0x80, 0x800, 0x10000, 0x10ffff, 0x110000, 0x200000, 0x4000000, 0x7fffffff].map { |v| x = [v].pack("U"); [x.bytesize, x.unpack1("U")] } }
t { [2**64].pack("U") }
t { [-1].pack("U") }
["\x80", "\xC3\x41", "\xC0\x80", "\xE0\x80\x80", "\xFE", "\xC3", "a\xC3\xA9b"].each { |x| t { x.b.unpack("U*") } }

# a splat past the old 1M-slot value stack (CRuby Feature #10440), strftime widths past 1 KiB and the ERANGE limit, `_` repeated across
# an optional and a keyword-rest param
def splat_rest(*a) = a.size
t { splat_rest(*(1..3_000_000)) }
tm = Time.utc(2000, 1, 2, 3, 4, 5)
t { [tm.strftime("%8192z").size, tm.strftime("%3000Y").size, tm.strftime("%2000N").size, tm.strftime("a" * 3000).size] }
t { tm.strftime("%100000000Y") }
lt = Time.new(2000, 1, 2, 3, 4, 5, "-09:30")
t { [lt.strftime("%_z"), lt.strftime("%_:z"), lt.strftime("%_::z"), lt.strftime("%_3z"), lt.strftime("%_6z"), lt.strftime("%-_z"), lt.strftime("%1500z")[-6..]] }
def us_foo(_ = 42, x, **_) = x
def us_g(_ = 1, **_) = _
t { [us_foo(1), us_foo(1, a: 0), us_foo(0, 1, a: 0), us_g, us_g(5), us_g(a: 1)] }

# Method#inspect of anonymous params (CRuby proc.c's rules), Array#zip with an endless / shared enumerator (Bug #17814),
# blockless permutation / combination sizes counted (and recounted after a change), Bignum Range#size / #count,
# ARGF#readlines(0)
def an1(*, **, &); end
def an2(...); end
def an3(a, ...); end
def an4(*, &); end
def an5(**); end
def an6(a, **, &); end
def an7(a, b = 1, *, d, &e); end
t { %i[an1 an2 an3 an4 an5 an6 an7].map { |m| method(m).inspect.sub(/ \S+:\d+>\z/, ">") } }
step = 0.step
pe = Enumerator.produce { step.next }
t { [%w(a b c).zip(pe), %w(a b c).zip(pe), [1, 2].zip(1..)] }
t { [[0, 1, 2, 4].permutation.size, (1..42).to_a.permutation(30).size, (1..100).to_a.combination(42).size, (1..100).to_a.repeated_permutation(30).size] }
ca = [1, 2, 3]
t { (-1..4).map { |k| [ca.permutation(k).size, ca.combination(k).size, ca.repeated_permutation(k).size, ca.repeated_combination(k).size] } }
cpe = ca.permutation(2)
ca << 4
t { [cpe.size, cpe.to_a.size, [].repeated_combination(0).size, [].repeated_combination(2).size] }
t { [(1..2**100).size, (1...2**100).size, (2**100..1).size, (1..2**100).count, (2**64...2**64).count] }
argf_path = File.join(__dir__, "argf_limit_tmp_#{$$}.txt")
File.write(argf_path, "a\nb\n")
begin
  t { ARGF.class.new(argf_path).readlines(0) }
  t { ARGF.class.new(argf_path).each_line(0).to_a }
  t { ARGF.class.new(argf_path).readlines }
ensure
  File.delete(argf_path)
end

# defined?(self.x): a private one is nil, a protected one "method"; `def obj.m` / define_singleton_method stay public
# inside `class << obj; private`; RubyVM is a Class; Queue#marshal_dump; Set::CoreSet
class DefSelfX
  def a = [defined?(self.pv), defined?(self.pt), defined?(self.pv = 1), defined?(pv), defined?(self.pub), defined?(self.nope)]
  private def pv = 1
  private def pv=(x); end
  protected def pt = 1
  def pub = 1
end
t { DefSelfX.new.a }
VIS_O = Object.new
class << VIS_O
  private
  VIS_O.define_singleton_method(:dsm) { 1 }
  def VIS_O.dd; 2; end
  def inner = 3
  define_method(:dm) { 4 }
end
t { [(VIS_O.dsm rescue $!.class), (VIS_O.dd rescue $!.class), (VIS_O.inner rescue $!.class), (VIS_O.dm rescue $!.class)] }
t { [RubyVM.class, (RubyVM.new rescue $!.class)] }
t { [(Thread::Queue.new.marshal_dump rescue $!), Thread::Queue.instance_method(:marshal_dump).owner, (Marshal.dump(Thread::SizedQueue.new(1)) rescue $!)] }
class MyCoreSet < Set::CoreSet; end
class MyCompatSet < Set; end
t { [MyCoreSet[[1, 2]], MyCoreSet.new([1]), Set::CoreSet.new([3]), Set::CoreSet.superclass, MyCompatSet[1], Set[1]] }

# String (test_string): arity of [] / sub / gsub / bytesplice, String.new(capacity:) is ASCII-8BIT and
# #initialize(capacity:) empties / refuses a frozen string, #undump keeps escapes #dump never makes, character
# boundaries (a stray UTF-8 continuation byte, Shift_JIS / EUC trail bytes), an own #respond_to? decides String#==,
# a dummy encoding refuses case mapping / strip (not lstrip), -str adopts a frozen receiver
t { "foo"[] }
t { "foo".sub }
t { "foo".gsub }
t { "hello".bytesplice(0, 5, "bye", 0) }
t { [String.new.encoding, String.new(capacity: 10).encoding, String.new("", capacity: 10).encoding, String.new(encoding: "UTF-8", capacity: 5).encoding] }
t { s = +"héllo"; s.send(:initialize, capacity: 100); [s, s.encoding] }
t { "".freeze.send(:initialize, capacity: 1) }
t { %q("\\q\\c\\z\\0\\a\\b\\v\\f\\#\\\\\\"\\s\\e\\C-a").undump }
t { ["hello\xBE".start_with?("hello"), "\xFF\xFE".start_with?("\xFF"), "héllo".start_with?("h\xC3"), "o\xBE\xBE".start_with?("o\xBE")] }
sj = "\x95\x5c".force_encoding("Shift_JIS")
t { [sj.delete_prefix("\x95"), sj.dup.delete_suffix!("\x5c"), sj.end_with?("\x5c"), sj.start_with?("\x95")] }
t { e = "\xA4\xA2".force_encoding("EUC-JP"); [e.start_with?("\xA4".force_encoding("EUC-JP")), e.end_with?("\xA2".force_encoding("EUC-JP"))] }
req = Object.new
def req.respond_to?(arg) = [:to_str].include?(arg) ? nil : super
def req.to_str = ""
def req.==(other) = "" == other
t { ["" == req, "" != req, "".send(:==, req)] }
dm = "あ".encode("ISO-2022-JP")
%i[upcase downcase capitalize swapcase strip lstrip rstrip upcase! strip! lstrip! rstrip!].each { |m| t { dm.dup.send(m).encoding } }

# Marshal (test_marshal): ENV / ARGF refuse, Range subclasses keep their ends and ivars, a cyclic Range, a Time
# subclass, a Regexp record without an encoding ivar is ASCII-8BIT, exceptions hide koruby's internal ivars but
# keep the data (a KeyError its receiver), freeze: true interns only plain Strings and freezes after the 'I' ivars,
# a Regexp subclass is rebuilt without its own #initialize, prepended singleton modules; Regexp#inspect escapes
def mrt(o, **kw) = Marshal.load(Marshal.dump(o), **kw)
t { Marshal.dump(ENV) }
t { Marshal.dump(ARGF) }
class MyRangeX < Range; def initialize(v, *args) super(*args); @v = v; end end
t { r = mrt(MyRangeX.new(4, 5, 8, false)); [r.class, r, r.instance_variables, r.instance_variable_get(:@v)] }
class CyclicRangeX < Range; def <=>(other); true; end; end
t { o1 = CyclicRangeX.allocate; o1.instance_eval { initialize(o1, o1) }; x = mrt(o1); [x.begin.equal?(x), x.end.equal?(x)] }
class MyTimeX < Time; def initialize(v, *args) super(*args); @v = v; end end
t { tm = mrt(MyTimeX.new(10)); [tm.class, tm.instance_variables] }
t { tz = MyTimeX.at(100, 123456789, :nsec).getlocal("+05:30"); x = mrt(tz); [x.class, x == tz, x.utc_offset, x.nsec] }
t { [Marshal.load("\004\b/\b\343\201\202\000").encoding, Marshal.load("\004\b/\b\343\201\202\000") == Regexp.new("あ".force_encoding("ASCII-8BIT"))] }
t { e = (Object.new.no_such_method rescue $!); x = mrt(e); [e.instance_variables, x.instance_variables, x.name, x.args, (x.receiver rescue $!.class), x.message] }
t { k = ({a: 1}.fetch(:b) rescue $!); y = mrt(k); [y.key, y.receiver, k.instance_variables] }
class MyStringX < String; def initialize(v, *args) super(*args); @v = v; end end
t { s = mrt(MyStringX.new(10, "a"), freeze: true); [s.class, s.frozen?, s.instance_variables] }
t { str = MyStringX.new(10, "b"); str.instance_eval { @v = str }; s = mrt(str, freeze: true); [s.class, s.frozen?, s.instance_eval { @v }.equal?(s)] }
class MyRegexpX < Regexp; def initialize(v, *args) super(*args); @v = v; end end
t { r = mrt(MyRegexpX.new(10, "a")); [r.class, r.instance_variables, r.frozen?, mrt(MyRegexpX.new(1, "b"), freeze: true).frozen?] }
module PreMX; end
class MyOX; end
t { o = MyOX.new; o.singleton_class.prepend(PreMX); [Marshal.dump(o), mrt(o).singleton_class.ancestors.first(3).map { _1.to_s.sub(/0x\h+/, "") }] }
t { [/#{"\xff\xe3\x81\x82".b}/n, Regexp.new("\xff".b), Regexp.new("a\xe3\x81\x82".b), Regexp.new("\x01\x7f".b), %r{a/b}, /é/i] }
t { [Regexp.new("\xff".b).inspect.encoding, /a/.inspect.encoding, /é/.inspect.encoding, Regexp.new("é".encode("EUC-JP")).inspect.encoding] }

# Warning[:performance] (test_optimization): CRuby's list of optimized methods, warned once each, at the undef /
# def / define_method / remove_method line (not for an alias)
perf_src = <<~'RUBY'
  Warning[:performance] = true
  class Integer
    undef -
    def -(x) = 1
    def +(x) = 1
    def +(x) = 2
    undef ^
    def ^(x) = 3
  end
  class String
    alias length size
  end
  class Array
    define_method(:max) { 0 }
  end
  class Hash
    remove_method :empty?
  end
  class NilClass
    undef nil?
    def nil? = true
  end
RUBY
t { IO.popen([RbConfig.ruby, "-e", perf_src], err: [:child, :out], &:read).lines.reject { _1.include?("method redefined") }.map { _1.sub(/\A-e/, "E") } }
# "#{x}" with a redefined #to_s that answers a non-String: rb_any_to_s
to_s_src = <<~'RUBY'
  class Symbol; undef to_s; def to_s(*a) = a[0]; end
  class NilClass; undef to_s; def to_s(*a) = a[0]; end
  class Integer; undef to_s; def to_s(*a) = a[0]; end
  p ["#{:foo}", "#{nil}", "#{-1}"].map { _1.sub(/0x\h+/, "0x") }
  p Marshal.load(Marshal.dump([:a, :b, :a]))
RUBY
t { IO.popen([RbConfig.ruby, "-e", to_s_src], err: [:child, :out], &:read) }

# sprintf (test_sprintf / test_sprintf_comb): NaN takes the sign flags, %#.No's precision zeros are the leading 0,
# %f of an Integer / Rational is exact, the argument-mixing errors, NUM2INT on `*`, a second name in a directive,
# %<name> uses a Hash default, US-ASCII "%c" % 0x80 is ASCII-8BIT, %a stays 0x1.… (subnormal, rounding carry)
t { [sprintf("% -5.200g", Float::NAN), sprintf("%#+20.9999g", Float::NAN), sprintf("% f", Float::NAN), sprintf("%+a", Float::NAN)] }
t { [sprintf("% #+-020.8o", 3), sprintf("%#o", 0), sprintf("%#.0o", 0), sprintf("%#x", 0)] }
t { [sprintf("%f", 100**60), sprintf("%.60f", 0.1r), sprintf("%.3f", 1/3r), sprintf("%10.2f", -2/3r), sprintf("%.0f", -1/2r), sprintf("%#.0f", 5), sprintf("%f", 2**60)] }
t { sprintf("%1$*d", 3) }
t { sprintf("%1$<key2>s", key: "v") }
t { sprintf("%1${key2}s", key: "v") }
t { sprintf("%<key><key2>s", key: 1) }
t { sprintf("%<key>{key2}", key: 1) }
t { sprintf("%.*999999999999999999999999999999$d", 1) }
t { sprintf("%.*d", 2**40, 1) }
t { sprintf("%*d", -(2**40), 1) }
t { sprintf("%*c", 2147483647, 0x80) }
t { sprintf("%<location>s", Hash.new { |h, k| k.to_s }) }
t { [sprintf("%c".encode("US-ASCII"), 0x80).encoding, sprintf("%c", 0x3042).encoding] }
t { [4.9e-324, 2.2250738585072009e-308, 1.9999999, 1.5].map { |v| [sprintf("%a", v), sprintf("%.3a", v), sprintf("%.0a", v), sprintf("%20a", v)] } }

# Module (test_module): an include into an already-included module adds nothing twice, what a prepended module
# includes dedups like an include, Module#< sees a module prepended into an included one, const_get follows the
# ancestry (a prepended module first), name checks (@@ / attr / const paths), a frozen class's constant visibility
t {
  m1 = Module.new { def foo = [:m1] + super }
  m2 = Module.new { def foo = [:m2] + super }
  c = Class.new { def foo = [:c] }
  sc = Class.new(c) { include m2; def foo = [:sc] + super }
  o = sc.new
  sc.prepend m1
  a = o.foo
  m1.include m2
  [a, o.foo]
}
t { a = Module.new; b = Module.new { prepend a }; c = Class.new { include b }; [c < b, c < a] }
t { c = Class.new { const_set(:C, :c) }; m = Module.new { const_set(:C, :m) }; c.prepend m; sc = Class.new(c); [c.const_get(:C), sc.const_get(:C), sc::C] }
ncls = Class.new
t { ncls.class_variable_defined?(:"@@") }
t { ncls.class_variable_set(:"@@1", 1) }
t { ncls.class_eval { attr :"foo=" } }
t { ncls.class_eval { attr_reader :"$foo" } }
t { ncls.class_eval { attr_accessor :"あ$" } }
t { ncls.class_eval { attr_reader :foo? } }
t { ncls.class_eval { attr_reader :Foo, :_x, :"é" } }
t { Object.const_get("String::") }
t { Object.const_get("Math::PI::Foo") }
t { Object.const_defined?("Math::PI::Foo") }
t { Object.const_source_location("Math::PI::Foo") }
t { [Object.const_defined?("Comparable::String"), Object.const_defined?("Kernel::Integer"), Comparable.const_defined?("String"), Object.const_defined?("Object::String")] }
t { (Class.new { const_set(:A, 1) }.freeze.private_constant(:A) rescue $!.class) }
