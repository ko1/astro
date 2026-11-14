# define_method bodies reached through a send site's entry (2nd call on): backtrace, TracePoint, lambda
# return / break / next, escaped locals, super, __method__, cref.  Each case runs 3 times so the cache fills.
# (TracePoint :call / :b_call on a define_method'd method differs from CRuby already before 11/14: not here.)
define_method(:dz) { :b }
define_method(:d1) { |a| a }
define_method(:draise) { |a| raise ArgumentError, "x#{a}" }
define_method(:dcaller) { caller(0, 3).map { |s| s.sub(/^.*?:/, "") } }
define_method(:dlocs) { caller_locations(0, 3).map(&:label) }
define_method(:dret) { |a| return a * 2 if a > 0; :neg }
define_method(:dbrk) { |a| break a + 1 }
define_method(:dnext) { |a| next a + 2 }
define_method(:dclos) { |a| x = a; -> { x += 1 } }
define_method(:dbind) { |a| y = a + 1; binding }
define_method(:dname) { __method__ }
define_method(:dself) { self }
define_method(:dlocal) { |a| b = a; c = b + 1; [a, b, c] }
define_method(:dens) { |a| begin; raise "e" if a; :ok; rescue => e; :rescued; ensure; @ens = (@ens || 0) + 1; end }
define_method(:drec) { |n| n == 0 ? 0 : 1 + drec(n - 1) }
define_method(:dblkin) { |a| [1, 2].map { |v| v + a } }
define_method(:dyield_proc) { |pr| pr.call }

def via_m(k) = d1(k)

3.times do |i|
  p dz, d1(i)
  begin
    draise(i)
  rescue ArgumentError => e
    p e.message, e.backtrace.map { |s| s.sub(/^.*?:/, "") }, e.backtrace_locations.map(&:label)
  end
  p dcaller, dlocs
  p dret(i), dret(-1), dbrk(i), dnext(i)
  f = dclos(i); p f.call, f.call
  b = dbind(i); p b.local_variable_get(:y), b.local_variables
  p dname, dself.equal?(self), dlocal(i), dens(i.odd?), @ens
  p drec(10), dblkin(i), via_m(i)
  p dyield_proc(proc { :pp })
end

def outer_m
  r = dyield_proc(proc { return :from_outer })
  [:not_reached, r]
end
3.times { p outer_m }

class Base; def hi(a) = "base#{a}"; end
class Sub < Base
  define_method(:hi) { |a| "sub(" + super(a) + ")" }
  define_method(:me) { __method__ }
  define_method(:bt) { caller(0, 2).map { |s| s.sub(/^.*?:/, "") } }
  define_method(:defin) { |a| def made_inside = :mi; a }
  K = 42
  define_method(:konst) { K }
  @@cv = 7
  define_method(:cvar) { @@cv }
end
s = Sub.new
3.times do |i|
  p s.hi(i), s.me, s.bt, s.defin(i), s.konst, s.cvar
  p s.respond_to?(:made_inside)
end

def deep(n) = n == 0 ? 0 : d1(deep(n - 1))
begin
  dinf = nil
  define_method(:dinf) { |n| dinf(n + 1) }
  dinf(0)
rescue SystemStackError => e
  p e.class
end
p deep(100)
