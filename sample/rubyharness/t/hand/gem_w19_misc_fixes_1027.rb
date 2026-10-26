# w19 / w20 gem suites (2026-10-27): padrino (exit!), active_interaction (Integer(x, 0)), zentest (TrueClass#===),
# figaro / yell (ENV), rack-mini-profiler (Process module functions), spy (send#parameters), rack-unreloader ($gvar
# naming), moneta (Marshal of a UTF-8-tagged dump), snmp (Comparable on an Array subclass), rdf (alias of send,
# BigDecimal#round(half:)), roo (Array subclass Hash keys), jekyll (glob "["), action_caching (instance_exec(&:sym))
pid = fork { exit! }
Process.wait(pid)
p $?.exitstatus
p Integer(3.7, 0), Integer(Rational(7, 2), 0), (Integer(3.7, 10) rescue $!.class), (Integer(nil, 0) rescue $!.class)
p TrueClass.public_instance_methods(false).sort, NilClass.instance_method(:===).owner, true === true, nil === false

ENV["KZ_W19_PROBE"] = "1"
p ENV.is_a?(Enumerable), ENV.detect { |k, _| k == "KZ_W19_PROBE" }, ENV.each_with_object([]) { |(k, v), a| a << v if k == "KZ_W19_PROBE" }
calls = []
orig = ENV.method(:key?)
ENV.define_singleton_method(:key?) { |k| calls << k; orig.call(k) }
p ENV.delete("KZ_W19_PROBE"), ENV.delete("KZ_W19_NONE") { |n| "nf #{n}" }, calls
ENV.singleton_class.send(:remove_method, :key?)

p Process.private_instance_methods(false).include?(:clock_gettime), Process.singleton_methods(false).sort - Process.private_instance_methods(false)
p Object.new.extend(Process).send(:pid) == Process.pid
p Object.instance_method(:send).parameters, Object.instance_method(:public_send).parameters

$w19_app = Class.new
p $w19_app.name

r = Random.new(1)
w = Array.new(4) { r.rand(-2**61...2**61) }
p Marshal.load(Marshal.dump(w).force_encoding("UTF-8")) == w

class Oid < Array
  include Comparable
end
p Oid.new([1, 2]) < Oid.new([1, 3]), Oid.new([2]) >= Oid.new([1])

class Sol
  alias_method :__send, :send
  undef_method :send
  def each; yield 1; yield 2; end
  private def pv = :pv
end
acc = []
p Sol.new.__send(:each) { acc << _1 }, acc, Sol.new.__send("pv")

require "bigdecimal"
d = BigDecimal("2.5")
p d.round(half: :even), d.round(half: :up), d.round(1, half: :down), (d.round(half: :x) rescue $!.message), d.round, d.round(half: nil)

class Coord < Array; end
h = { Coord.new([1, 2]) => 1 }
p h[[1, 2]], { [1, 2] => :plain }[Coord.new([1, 2])], h.key?(Coord.new([1, 2]))
big = {}
50.times { |i| big[Coord.new([i, i])] = i }
p big[[7, 7]]

require "tmpdir"
Dir.mktmpdir do |dir|
  Dir.mkdir(File.join(dir, "d["))
  File.write(File.join(dir, "d[", "f.txt"), "")
  Dir.chdir(dir) { p Dir.glob("d[/*"), Dir.glob("d\\[/*"), Dir.glob("[d]*") }
end

class Cv
  def run = instance_exec(self, &:prot)
  def run_priv = (instance_exec(self, &:priv) rescue $!.class)
  protected def prot = :ok
  private def priv = :ok
end
p Cv.new.run, Cv.new.run_priv, (:prot.to_proc.call(Cv.new) rescue $!.class)

class MySet < Set
  def initialize(e = nil) = (@a = []; super)
  def add(o) = (@a << o unless @a.include?(o); self)
  def delete(o) = (@a.delete(o); self)
  def each(&b) = (b ? (@a.dup.each(&b); self) : enum_for(:each))
  def size = @a.size
end
ms = MySet.new(%w[one two three])
p MySet.ancestors.take(3), ms.select { true }, ms.map(&:size), ms.count
ms.delete_if { |o| o.start_with?("t") }
p ms.to_a, Set::CoreSet.ancestors.take(2)

class KwErr < StandardError
  def initialize(m = nil, http: nil) = (super(m); @http = http)
  attr_reader :http
end
orig_init = KwErr.instance_method(:initialize)
KwErr.define_method(:initialize) { |*a, **k, &b| orig_init.bind_call(self, *a, **k, &b) }
p KwErr.new("x", http: 3).http, KwErr.new("x", http: 3).message
class DmErr < StandardError
  define_method(:initialize) { |m = "d"| super("[#{m}]") }
end
p DmErr.new.message, (raise DmErr rescue $!.message), (raise DmErr, "y" rescue $!.message)

class NoBang < BasicObject
  undef_method :!
  def method_missing(sym, *) = sym
end
p !NoBang.new

module Warning
  def self.warn(msg, category: nil) = (print "W: ", msg.sub(/\A.*\//, ""))
end
$VERBOSE = true
$kz_unset_gvar_1027
$VERBOSE = false
