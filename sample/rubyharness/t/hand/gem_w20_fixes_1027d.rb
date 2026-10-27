# w20 gem suites (2026-10-27, 4): anyway_config / yabeda (refinement order, refined call from a cached site),
# action_args (a class body's / eval's refinements in a block reified elsewhere), docx / zip_kit (Zlib streams,
# crc32_combine, StringIO#read into a buffer, Ractor#join), rollbar (Thread prepend, TracePoint :raise)
module DDx
  refine(::Hash) { def kz_dd = [:hash, size] }
  refine(::Array) { def kz_dd = [:array, size] }
  refine(::Object) { def kz_dd = :object }
  refine(::Module) { def kz_dd = :module }
end
module DDy
  refine(::Comparable) { def kz_dd = :comparable }
end
class KzEnv
  using DDx
  def fetch(x) = {a: x}.kz_dd
  def all = [{}.kz_dd, [1].kz_dd, 1.kz_dd, String.kz_dd, nil.kz_dd]
end
p KzEnv.new.all
i = 0
while i < 3; p KzEnv.new.fetch(i); i += 1; end
3.times { p KzEnv.new.fetch(:t) }
class KzEnv2
  using DDy
  using DDx
  def cmp = ["s".kz_dd, 1.kz_dd]
end
p KzEnv2.new.cmp

module KzPH
  refine(Object) { def kz_ph = :refined }
end
class KzBase
  def self.t1(name, &block) = define_method(name, &block)
  def self.sub(&block) = class_eval(&block)
end
def kz_run(o, m) = o.__send__(m)
using KzPH
class KzTC < KzBase
  t1("a") { (Object.new.kz_ph rescue $!.class) }
  sub do
    eval <<-E
      t1("b") { (Object.new.kz_ph rescue $!.class) }
      sub { t1("c") { (Object.new.kz_ph rescue $!.class) } }
    E
    t1("d") { (Object.new.kz_ph rescue $!.class) }
  end
end
p %w[a b c d].map { kz_run(KzTC.new, _1) }

require "zlib"
zs = Array.new(12) { Zlib::Deflate.new(-1, -15) }
s = "hello zlib " * 300
outs = zs.map { |z| z.deflate(s, Zlib::NO_FLUSH) + z.finish }
p outs.map(&:bytesize).uniq.size, Zlib::Inflate.new(-15).inflate(outs[11]) == s
p Zlib.crc32_combine(Zlib.crc32("This is some data"), 45678, 12910), Zlib.crc32_combine(1, 2, 3), Zlib.adler32_combine(123456789, 987654, 100000)
p Zlib.crc32_combine(Zlib.crc32("ab"), Zlib.crc32("cd"), 2) == Zlib.crc32("abcd"), Zlib.crc32, Zlib.crc32(nil), Zlib.crc32("a", nil)
p((Zlib.crc32("a", 2**64) rescue $!.class), Zlib.crc32("a", 2**63))
begin; Zlib::Inflate.inflate("xx"); rescue Zlib::Error => e; p e.class, e.cause; end

require "stringio"
io = StringIO.new("héllo")
b = +"あ"
p io.read(3, b), b.encoding, io.pos, io.read(10, b), io.read(1, b), b
p((StringIO.new("ab").read(1, "x".freeze) rescue $!.class))
b2 = +"zz"; p StringIO.new("abc").read(0, b2), b2
p((StringIO.new("ab").read("1") rescue $!.message))

$stderr.reopen(File::NULL)   # the Ractor API warning
r = Ractor.new { 42 }
p r.join.equal?(r), r.value, (r.value rescue $!.message), Ractor::Port.new
Thread.report_on_exception = false
r2 = Ractor.new { raise "boom" }
p((r2.join rescue [$!.class, $!.cause&.message]), (r2.join rescue [$!.class, $!.message, $!.cause]))

module KzTP
  def initialize(*args)
    self[:kz] ||= 42
    super
  end
end
Thread.prepend(KzTP)
t = Thread.new(5) { |x| x * 2 }
p t[:kz], t.value, t.instance_of?(Thread)

ev = []
tp = TracePoint.new(:c_call, :c_return, :raise) do |tr|
  ev << [tr.event, tr.event == :raise ? tr.raised_exception.class : tr.method_id, tr.lineno,
         (tr.raised_exception.backtrace&.size if tr.event == :raise)]
end
def kz_m = {}.kz_invalid
tp.enable
begin; raise "x"; rescue; end
begin; kz_m; rescue NoMethodError; end
begin; [].fetch(9); rescue IndexError; end
begin; [1].each { raise ArgumentError }; rescue ArgumentError; end
tp.disable
ev.each { p _1 if %i[raise fetch each].include?(_1[0]) || %i[raise fetch each method_missing].include?(_1[1]) || _1[0] == :raise }

# protobuf (a block's @@var under an instance_exec caller, Object as a namespace), wisper-rspec (#method and
# respond_to_missing?), numbers_in_words (Math.log10 of a Bignum), subprocess (exec arguments, blocking stdio)
class KzGen
  def run
    @@am ||= {}
    [1].each { @@am[:b] = 2 }
    [1].each { @@cnt = (@@cnt rescue 0) + 1 }
    [@@am, @@cnt]
  end
end
class KzEG; end
kg = KzGen.new
p KzEG.new.instance_exec { 2.times.map { kg.run } }
Object.module_eval "module KzPu; class Ty; end; end"
class Object; module KzQa; end; end
module KzM; class Object; class Z; end; end; end
p KzPu.name, KzPu::Ty.name, KzQa.name, KzM::Object::Z.name
class KzER
  def respond_to?(m) = true
  def respond_to_missing?(*) = true
  def method_missing(n, *a) = [n, *a]
end
km = KzER.new.method(:id)
p km.call(1), km.arity, km
class KzA; def respond_to?(*) = true; end
p((KzA.new.method(:nope) rescue $!.class))
p (1..400).map { |e| [e, Math.log10(10**e)] }.reject { |e, v| v == e }.size, Math.log10(10**57), Math.log(10**400, 10), Math.log(10**57, 10), Math.log2(2**1030)
p((exec(["not", "not"], [:allowed], "5") rescue [$!.class, $!.message]))
rr, ww = IO.pipe
ww.write_nonblock("in")
ww.close
pid = fork do
  STDIN.reopen(rr)
  exec("sh", "-c", "grep -c . /dev/stdin && [ $(( $(awk '/^flags/ {print $2}' /proc/self/fdinfo/0) & 04000 )) -eq 0 ] && echo blocking")
end
Process.wait pid
