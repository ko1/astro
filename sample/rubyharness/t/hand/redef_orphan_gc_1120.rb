# A replaced `def` stays usable for the frames still running it and for a Method taken before, across (major) GCs;
# once nothing names it, it must not keep its class alive.
class RD
  def self_redef(n)
    return n if n == 0
    RD.class_eval("def self_redef(n) = [:new, n]") if n == 3
    GC.start
    a = [n, __method__, caller(0).first[/in '.*'/]]
    [a, self_redef(n - 1)]
  end
  def old = :old
end
m = RD.new.method(:old); um = RD.instance_method(:old)
class RD; def old = :new; end
3.times { GC.start; Array.new(5000) { "g" * 8 } }
p RD.new.self_redef(4), m.call, um.bind(RD.new).call, RD.new.old

class Base; def v = [:base]; end
class Kid < Base
  def v; r = yield; GC.start; super + [:kid1, r]; end
end
k = Kid.new
p k.v { Kid.class_eval("def v = super() + [:kid2]"); GC.start; k.v }

module MF; def helper(x) = x * 2; module_function :helper; end
p MF.helper(2), Object.new.extend(MF).send(:helper, 3)
class AC; def a = 1; alias_method :orig_a, :a; def a = orig_a + 10; end
p AC.new.a, AC.new.orig_a

# a block frame of the old body survives its method being replaced, with its locals
class BL
  def each_twice; x = :kept; [1, 2].each { |i| BL.class_eval("def each_twice = :replaced") if i == 1; GC.start; yield [i, x] }; end
end
out = []; BL.new.each_twice { out << _1 }; p out, BL.new.each_twice { }

# define / replace / drop in a loop: answers stay right, old classes are not needed
r = 200.times.map do |i|
  Object.send(:remove_const, :Tmp) if Object.const_defined?(:Tmp)
  eval "class Tmp; def a = #{i}; def a = #{i} + 1; def b = a * 2; alias c b; undef b; end"
  GC.start if i % 40 == 0
  [Tmp.new.a, Tmp.new.c]
end
p r.first, r.last, r.uniq.size
begin; raise "x"; rescue => e; p e.backtrace_locations.first.lineno; end
