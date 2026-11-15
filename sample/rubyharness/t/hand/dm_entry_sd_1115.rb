# define_method bodies through the baked entry (EXPERIMENT DMSD), and constant reads across reassign / remove / a growing table.
# Each case runs 3 times so the caches fill; the same paths are also driven from
# instance_eval / class_eval (a parked cref at the entry) and with the block shared by several methods.
class Shared
  %i[sa sb sc].each_with_index do |nm, k|
    define_method(nm) { |x| [__method__, x + k] }
  end
  [:t0, :t1].each { |nm| define_method(nm) { __method__ } }
  define_method(:loc3) { |a, b, c| d = a + b; e = d * c; f = [d, e]; f << (a..c).to_a.sum; f }
  define_method(:alloc) { |n| s = +""; n.times { |i| s << i.to_s }; [s, s.size] }
  define_method(:nest) { |a| loc3(a, a + 1, a + 2).map { |v| v.is_a?(Array) ? v : v + 1 } }
  define_method(:redo1) { |a| @r = (@r || 0) + 1; redo if @r % 3 != 0; [a, @r] }
  define_method(:esc) { |a| l = a; [-> { l += 1 }, binding] }
  define_method(:thr) { |a| throw :t, a * 3 }
  define_method(:ens) { |a| begin; return a; ensure; @e = (@e || 0) + 1; end }
  define_method(:rz) { raise TypeError, "tz" }
  define_method(:defd) { |a| def inner_def = :in; a }
  define_method(:blkuse) { |a, &b| b ? b.call(a) : :noblk }
  define_method(:opt) { |a, b = 2| [a, b] }
  define_method(:rest) { |*r| r }
  define_method(:kw) { |a, k: 1| [a, k] }
  attr_reader :e
end

o = Shared.new
3.times do |i|
  p o.sa(i), o.sb(i), o.sc(i), o.t0, o.t1
  p o.loc3(i, 2, 3), o.alloc(i + 3), o.nest(i), o.redo1(i)
  f, b = o.esc(i); p f.call, f.call, b.local_variable_get(:l), b.local_variables
  p catch(:t) { o.thr(i) }, o.ens(i), o.e
  begin
    o.rz
  rescue TypeError => e
    p e.message, e.backtrace_locations.first(2).map(&:label), e.backtrace.size
  end
  p o.defd(i), o.respond_to?(:inner_def), o.blkuse(i), o.blkuse(i) { |v| v + 10 }
  p o.opt(i), o.opt(i, 9), o.rest, o.rest(i, 2), o.kw(i), o.kw(i, k: 5)
  p o.method(:sa).call(i), o.public_send(:sb, i), o.send(:sc, i), o.method(:sa).arity, o.method(:loc3).parameters
end

# the entry with a `def` / class variable cref parked (instance_eval / class_eval / instance_exec callers)
class Host
  define_method(:hz) { :hz }
  define_method(:h1) { |a| a + 1 }
  define_method(:hdef) { |a| def hd_made = a; :made }
  def run(i) = [hz, h1(i)]
end
h = Host.new
3.times do |i|
  p h.instance_eval { [hz, h1(i)] }
  p Host.class_eval { new.run(i) }
  p h.instance_exec(i) { |v| [hz, h1(v), run(v)] }
  p h.instance_eval { hdef(i) }, h.singleton_methods.sort, Host.instance_methods(false).sort
  p Host.class_eval { h.hdef(i) }, Host.instance_methods(false).sort
  class << h; remove_method(:hd_made) rescue p :none; end
  Host.send(:remove_method, :hd_made) rescue p :none2
end

# redefinition, another block under the same name, a lambda / method object as the body
class Redef
  define_method(:m) { 1 }
end
r = Redef.new
3.times { p r.m }
class Redef; define_method(:m) { |a = 5| a }; end
3.times { p r.m }
l = ->(a) { a * 2 }
Redef.send(:define_method, :m, &l)
3.times { |i| p r.m(i) }
Redef.send(:define_method, :m, o.method(:sa))  rescue p $!.class
Redef.send(:define_method, :m2, Shared.instance_method(:t0)) rescue p $!.class
begin; r.m; rescue ArgumentError => e; p e.message; end
3.times { |i| p((r.m(i) rescue $!.class)) }

# arity errors keep the lambda's message, at the entry too
class Ar; define_method(:a2) { |a, b| [a, b] }; end
3.times do
  begin; Ar.new.a2(1); rescue ArgumentError => e; p e.message; end
  begin; Ar.new.a2(1, 2, 3); rescue ArgumentError => e; p e.message; end
  p Ar.new.a2(1, 2)
end

# recursion and a deep stack through the entry
class Rec
  define_method(:fib) { |n| n < 2 ? n : fib(n - 1) + fib(n - 2) }
  define_method(:down) { |n| n == 0 ? :bottom : down(n - 1) }
  define_method(:inf) { |n| inf(n + 1) }
end
p Rec.new.fib(15), Rec.new.down(500)
begin; Rec.new.inf(0); rescue SystemStackError => e; p e.class; end
p Rec.new.fib(10)

# threads: the entry's interrupt poll
ths = 3.times.map { |k| Thread.new { x = 0; 20_000.times { x += Rec.new.fib(3) + k }; x } }
p ths.map(&:value)

# constants: reassign, remove + define again, a nearer definition appearing later, a class-level read
CC = 1
def rd = CC
3.times { p rd }
$VERBOSE = nil
CC = 2
3.times { p rd }
Object.send(:remove_const, :CC)
p((rd rescue $!.class))
CC = 3
3.times { p rd }
module Mo
  def self.rd = KV
  def self.rd2 = [KV, ::KV]
end
KV = :top
3.times { p Mo.rd, Mo.rd2 }
module Mo; KV = :inner; end
3.times { p Mo.rd, Mo.rd2 }
class Kb; X = 1; def x = X; end
class Kd < Kb; def y = X; end
3.times { p Kd.new.x, Kd.new.y }
class Kd; X = 2; end
3.times { p Kd.new.x, Kd.new.y }
200.times { |i| Object.const_set("GROW#{i}", i) }   # the table moves under a filled cache
3.times { p rd, Mo.rd, Kd.new.y, GROW199 }
p h.instance_eval { CC }, Host.class_eval { KV }, eval("CC + 1"), binding.eval("KV")
