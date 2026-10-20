# Ruby 4.1: Set results keep compare_by_identity; no Class#initialize, Module#initialize runs the block (a Module
# subclass's super(&b)); curry's arity goes through #to_int; a bound UnboundMethod inspects as its module; a pinned
# visibility clone keeps its body; Time.gm components are range-checked as CRuby's time_arg
s = Set[1, 2].compare_by_identity
%w[(s&[1]) (s|[1]) (s-[1]) (s^[1]) s.dup.map!{_1} s.flatten s.classify{1}.values[0] s.divide{1}.first
   s.divide{|a,b|true}.first Set[1,Set[2]].compare_by_identity.flatten Set[1,Set[2]].compare_by_identity.flatten!].each do |x|
  puts "#{x} #{eval(x).compare_by_identity?}"
end

class MM1020 < Module
  def initialize(*a, &b) = super(&b)
end
p MM1020.new { def q() = 1 }.instance_methods
c = Class.new; c.send(:initialize) { def z() = 1 }
p c.instance_methods(false), Class.private_instance_methods(false).include?(:initialize),
  Module.private_instance_methods(false).include?(:initialize), Integer.send(:initialize)

o = Object.new; def o.to_int() = 2
p proc { |x, y| x + y }.curry(o)[1][2], proc { |x, *y| x }.curry(1r)[42], (proc {}.curry("x") rescue $!), proc { |x| x }.curry(nil)[3]

mod = Module.new { def foo; end }; cls = Class.new { include mod }; x = cls.new
p x.method(:foo).unbind.bind(x).inspect.include?("Class"), x.method(:foo).inspect.include?("Class")

class C0_1020; def foo = [:foo]; end
class C1_1020 < C0_1020; def foo = super + [:bar]; end
class C2_1020 < C1_1020; private :foo; end
m2 = C2_1020.instance_method(:foo)
class C1_1020; remove_method :foo; def foo = [:bar2]; end
p m2.bind_call(C2_1020.new), C2_1020.new.send(:foo)

[[2000, 13], [2000, 16], [2000, 4, 31], [2000, 1, 1, 24, 1], [2000, 1, 1, 24, 0, 0], [2000, 1, 1, 2**40], [2000, 1, 1, 1.5e30],
 [2000, 1, 1, 0, 0, 1e19], [2000, 1, 1, 0, 0, 2**70], [2000, 1, 1, 0, 0, 61], [2000, 1, 1, 0, 0, 60.5], [2000, 1, 0], [2000, 1, 1, -1]].each do |a|
  p [a, Time.gm(*a)]
rescue => e
  p [a, e]
end
r = Object.new; def r.to_int = 0; def r.to_r = nil
p((Time.gm(2000, 1, 1, 0, 0, r) rescue $!))
def r.to_r = Rational(23, 2)
p Time.gm(2000, 1, 1, 0, 0, r).subsec
q = Object.new; def q.to_r = 5r
p((Time.gm(2000, 1, 1, 0, 0, q) rescue $!))
