# Caches that still hold a dead class when the quarantine (KORUBY_QUAR, 16384) is released (2026-11-03): the first new
# class takes the dead one's address.  A build that releases without clearing them answers with the dead class's entry.
# (No include / def between the fill and the check: those clear every cache anyway.)
def call_k(o) = o.k
def call_s(o) = o.s
def call_r(o) = o.respond_to?(:zz)
def call_send(o) = o.send(:k)
class KP; def k = :p; def s = :p; def t = :p; def zz = 1; end
class KQ; def k = :q; def s = :q; def t = :q; end
module SM; def s = super; end
module TM; def t = super; end   # another super site: its entries push x's out of the vm's super table, which holds classes
class KPS < KP; include SM; end
class KPT < KP; include TM; end
class KQS < KQ; include SM; end
class KPU < KPS; undef_method :k; end   # the vm's undef answers key on the class too
bad = Hash.new(0)
1.times do
  x = Class.new(KPS).new
  call_k(x); call_s(x); call_r(x); call_send(x)
  u = Class.new(KPU).new
  begin; call_k(u); rescue NoMethodError; end
  x = u = nil
  Array.new(3000) { Class.new(KPT).new }.each(&:t)
  junk = Array.new(17000) { Class.new }
  junk = nil
  GC.start
  GC.start
  ys = Array.new(64) { Class.new(KQS).new }
  ys.each do |y|
    bad[:ic] += 1 if (call_k(y) rescue :undef) != :q
    bad[:super] += 1 if call_s(y) != :q
    bad[:respond_to] += 1 if call_r(y)
    bad[:send] += 1 if call_send(y) != :q
  end
end
p bad
