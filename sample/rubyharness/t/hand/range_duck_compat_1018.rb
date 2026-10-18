# Range: initialize on a frozen allocate, a #to_str begin/end iterating like Strings, a begin/end/exclude_end?
# object indexing Array/String, #succ ranges whose #<=> turns nil, bsearch past a Fixnum / without a block / at -0.0,
# step with a non-numeric end, a coercible step, a Rational range, a Time going backwards.  Math.log(x, base) the
# way CRuby splits a Bignum.  IO: popen "r:ext:int", dup keeping the encodings, set_encoding of an unknown name.
require 'delegate'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, 'XX')}"; end
t(:alloc_frozen) { Range.allocate.frozen? }
t(:frozen_init) { r = Range.allocate; r.freeze; r.__send__(:initialize, 1, 2) }
t(:deleg) { (SimpleDelegator.new("9").."10").to_a }
t(:deleg2) { (SimpleDelegator.new("9")..).take(2) }
t(:deleg3) { ("9"..SimpleDelegator.new("10")).to_a }
class DuckRange; def initialize(b, e, x = false) = (@b, @e, @x = b, e, x); def begin = @b; def end = @e; def exclude_end? = @x; end
t(:duck) { "abcd"[DuckRange.new(1, 2)] }
t(:duck_ary) { [1, 2, 3, 4][DuckRange.new(1, 2, true)] }
t(:duck_aset) { a = [0]; (a[DuckRange.new(-10, 0)] = 1) rescue $!.class }
o1 = Object.new; o2 = Object.new
def o1.setcmp(v) = @c = v; def o1.<=>(x) = @c; def o2.setcmp(v) = @c = v; def o2.<=>(x) = @c
o1.setcmp(-1); o2.setcmp(0)
o1.define_singleton_method(:succ) { o2 }
r1 = (o1..o2); r2 = (o1...o2)
t(:each_obj) { a = []; r1.each { a << _1 }; a.size }
t(:each_obj_ex) { a = []; r2.each { a << _1 }; a.size }
o2.setcmp(nil)
t(:each_nilcmp) { a = []; r1.each { a << _1 }; a.size }
o = Object.new
class << o; def to_str() "a" end; def <=>(other) to_str <=> other end; end
t(:to_str_begin) { a = []; (o.."c").each { a << _1 }; a }
t(:to_str_endless) { a = []; (o..).each { a << _1; break if a.size >= 3 }; a }
t(:bs_noblk) { e = (42...666).bsearch; [e.size, e.each { _1 >= 200 }] }
t(:bs_float) { [(-1.0...0.0).bsearch { _1 >= 0 }, (-1.0..0.0).bsearch { _1 >= 0 }] }
b = 2**100
t(:bs_big) { [(0...).bsearch { _1 > b * 2 }, (b...).bsearch { _1 > b * 2 }, (...0).bsearch { _1 > -b * 2 }, (-b..b).bsearch { _1 >= 3 }] }
t(:bs_count) { n = 0; (-b..b).bsearch { n += 1; _1 >= b }; n }
num = Data.define(:value) do
  def coerce(o) = [o, 100]
  def <=>(o) = value <=> o
  def +(o) = with(value: value + o)
end
i = num.new(100)
t(:step_dataend) { [(100..i).step(10).to_a, (i..100).step(10).to_a, (100...i).step(10).to_a, (i...100).step(10).to_a] }
val = Struct.new(:val) do
  def coerce(num) = [self.class.new(num), self]
  def +(other) = self.class.new(val + other.val)
  def <=>(other) = other.is_a?(self.class) ? val <=> other.val : val <=> other
end
t(:step_coerce) { a = []; (0..5).step(val.new(2)) { a << _1 }; a }
t(:step_rational) { a = []; (0r..10r).step(2r) { a << _1 }; [a, (0r..3r).step.to_a, (0r..-4r).step(-2r).to_a] }
t(:step_time) { a = []; (Time.utc(2022, 2, 24)...).step(-1) { a << _1; break if a.size == 2 }; a }
t(:log) { [Math.log(2**101 + 1, 2), Math.log(2**2000, 2), Math.log(2**2000, 2**1500), Math.log(0, 2), Math.log(5, 0), (Math.log(2, -1) rescue $!.class)] }
t(:popen_enc) { IO.popen("printf '\\377'", "r:ascii-8bit") { |f| [f.external_encoding, f.internal_encoding, f.read] } }
t(:popen_enc2) { IO.popen("echo x", "r:shift_jis:euc-jp") { |f| [f.external_encoding, f.internal_encoding, f.read.encoding] } }
t(:dup_enc) { IO.pipe("utf-8:euc-jp") { |r, w| w << "あ"; w.close; r2 = r.dup; s = r2.read; r2.close; [s.encoding, s.bytes] } }
def Warning.warn(msg, **) = puts("warn: #{msg.sub(/\A.*?warning: /, '')}")
t(:set_enc_unknown) { IO.pipe { |r, w| r.set_encoding("fffffffffffxx"); w.puts "foo"; [r.gets, r.external_encoding] } }
t(:stderr_nil) { $stderr = nil }
