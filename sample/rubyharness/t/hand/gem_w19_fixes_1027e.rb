# w19 / w20 gem suites (2026-10-27, 5): fastimage (GzipReader reads its source as it goes), rdf-spec (private methods in
# `recv.m op= v`), ebnf (`using` in a block written in a class body), acts_as_tree (a def in a method of an extended module)
require "zlib"
require "stringio"
gz = Zlib.gzip("hello\nworld\nあ\n")
r = Zlib::GzipReader.new(StringIO.new(gz))
a = r.gets; b = r.read(3); c = r.read
p [a, a.encoding, b, b.encoding, c, c.encoding]
r = Zlib::GzipReader.new(StringIO.new(gz)); p r.getc.encoding, r.readchar, r.each_line.to_a, r.eof?, r.unused, r.pos, r.lineno
r = Zlib::GzipReader.new(StringIO.new(gz + "TRAIL")); r.read; p r.unused
p((Zlib::GzipReader.new(StringIO.new("")) rescue [$!.class, $!.message]))
p((Zlib::GzipReader.new(StringIO.new(gz[0, 12])).read rescue [$!.class, $!.message]))
bad = gz.dup; bad.setbyte(bad.bytesize - 6, bad.getbyte(bad.bytesize - 6) ^ 1)
badlen = gz.dup; badlen.setbyte(bad.bytesize - 2, 7)
[["crc", bad], ["len", badlen], ["nofoot", gz[0, gz.bytesize - 3]], ["mid", gz[0, 15]]].each do |nm, s|
  r = Zlib::GzipReader.new(StringIO.new(s))
  x = (r.read rescue [$!.class, $!.message])
  y = (r.eof? rescue [$!.class, $!.message])
  z = begin; r.close; :closed; rescue => e; [e.class, e.message]; end
  p [nm, x, y, z]
  r = Zlib::GzipReader.new(StringIO.new(s))
  p [nm, (r.gets rescue $!.class), (r.gets rescue $!.class), (r.gets rescue $!.class), (r.gets rescue [$!.class, $!.message])]
end
r = Zlib::GzipReader.new(StringIO.new(gz)); r.read(2); r.rewind; p r.read
big = Zlib.gzip("x" * 100000 + "\nend\n"); r = Zlib::GzipReader.new(StringIO.new(big)); p r.gets.bytesize, r.gets, r.gets
p Zlib::GzipReader.zcat(StringIO.new(gz + gz))
class KzOnce                                  # a source that raises past its end, read only as far as a line needs
  def initialize(s) = (@s = s; @i = 0)
  def read(n) = (raise IOError, "past end" if @i + n > @s.bytesize; r = @s.byteslice(@i, n); @i += n; r)
end
p Zlib::GzipReader.new(KzOnce.new(Zlib.gzip("first\n" + Random.new(1).bytes(20000)))).readline

o = Object.new
p(begin; o.format ||= 1; rescue => e; [e.class, e.message]; end)
class KzC
  def initialize; @x = 1; end
  private def x = @x
  private def x=(v); @x = v; end
  def bump = (self.x += 1; self.x ||= 9; self.x &&= x + 1; x)
  def other(o) = begin; o.x += 1; rescue => e; [e.class, e.message]; end
  protected def y = 5
  protected def y=(v); end
  def py(o) = (o.y += 1)
end
p KzC.new.bump, KzC.new.other(KzC.new), KzC.new.py(KzC.new)
p(begin; KzC.new.y += 1; rescue => e; [e.class, e.message]; end)
require "ostruct"
os = OpenStruct.new
p(begin; os.format ||= :ttl; rescue => e; [e.class, e.message]; end, os.format)

module KzR; refine(String) { def kzq = :q }; end
class KzP
  def self.term(&b) = (@b = b)
  def self.run = instance_eval { @b.call("s") }
  term { |v| using KzR; v.kzq }
  def m = [1].map { using KzR rescue $!.message }
  def self.cm = [1].map { (using KzR) rescue $!.message }
end
p((KzP.run rescue [$!.class, $!.message]), KzP.new.m, KzP.cm)

module KzATT
  def self.included(base) = base.extend(ClassMethods)
  module ClassMethods
    def att(cc)
      if cc
        def leaves = :leaves_cc
      else
        def self.leaves = :leaves_plain
      end
      def self.gen = :gen
    end
  end
end
class KzBase; include KzATT; end
class KzK1 < KzBase; att(true); end
class KzK2 < KzBase; att(false); end
p((KzK1.leaves rescue $!.class), (KzK2.leaves rescue $!.class), KzK1.gen, KzATT::ClassMethods.instance_methods(false).sort, KzK1.instance_methods(false))
class KzA; def self.mk = (def x = :x); end
class KzB < KzA; mk; end
p KzA.instance_methods(false), KzB.instance_methods(false)

# actionpack-action_caching: a Symbol#to_proc Proc run by instance_exec / instance_eval reaches a protected method
def kz_try = (yield rescue $!.class)
class KzSC
  protected def pm = :prot
  private def pv = :priv
end
class KzSF
  def ex(c) = (pr = :pm.to_proc; [kz_try { c.instance_exec(c, &pr) }, kz_try { c.instance_eval(&pr) }, kz_try { c.instance_exec(c, &:pv.to_proc) },
               kz_try { c.instance_exec(c, &:pm) }, kz_try { c.instance_eval(&:pm) }, kz_try { [c].map(&:pm) }, kz_try { pr.call(c) }])
end
p KzSF.new.ex(KzSC.new)

# benchmark-driver: a block forwarded to Struct.new / Data.define (`&block`) runs on its own closure (it segfaulted)
kz_x = 10
def kz_sfwd(*a, &b) = Struct.new(*a, &b)
KzX = kz_sfwd(:q) { define_method(:xx) { kz_x }; private; attr_accessor :z; def pr1 = 1; public; def pub2 = 2 }
p KzX.new(1).xx, KzX.private_instance_methods(false).sort, KzX.public_instance_methods(false).sort
def kz_dfwd(*a, &b) = Data.define(*a, &b)
KzD = kz_dfwd(:a) { def twice = a * 2; private def sec = 1 }
p KzD.new(a: 3).twice, KzD.private_instance_methods(false)
def kz_kfwd(*a, &b) = Struct.new(*a, keyword_init: true, &b)
KzK = kz_kfwd(:pre, :scr) { def full = "#{pre}#{scr}"; private; def h = 1 }
p KzK.new(pre: "a", scr: "b").full

# savon / rspec-core's `rspec_mocks_loaded?`: defined?(A::B.m) checks A::B without const_missing, the receiver evaluated once
module KzRM
  def self.const_missing(n) = ($kz_cm << n; 42)
end
$kz_cm = []
p defined?(KzRM::Nope), defined?(KzRM::Nope.foo), defined?(KzRM::Nope::Deeper), defined?(KzRM::Nope.foo.bar), defined?(KzRM::Nope.to_s), $kz_cm
$kz_calls = []
def kz_a = ($kz_calls << :a; Struct.new(:b).new(Struct.new(:c).new(1)))
p defined?(kz_a.b.c), defined?(kz_a.b.zz), defined?(kz_nope_m.b), $kz_calls
p defined?(String.new.size), defined?(Object::String.new), defined?(::String.new), defined?([].size.foo)

# warning gem: Warning.warn's caller for a `def` redefinition names the defining frame
$VERBOSE = true
module Warning
  def self.warn(msg, **kw) = ($kz_w << [msg.lines.first.sub(/^.*warning: /, "").chomp, caller(1, 2).map { _1.sub(/^.*\//, "") }])
end
$kz_w = []
class KzWF
  def m = 1
  def m = 2
end
def kz_wtop = 1
def kz_wtop = 2
$VERBOSE = false
$kz_w.each { p _1 }

# a method_missing-backed Method stays one through #unbind
class KzMB; def respond_to_missing?(*) = true; def method_missing(n, *a) = [n, *a]; end
kmm = KzMB.new.method(:ya); kum = kmm.unbind
p kmm.owner, kum.owner, kum, kum.bind_call(KzMB.new, 2), kum.bind(KzMB.new).owner
