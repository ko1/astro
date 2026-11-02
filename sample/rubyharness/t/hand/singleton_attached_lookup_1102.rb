# singleton class → its object (attached): attached_object, to_s, singleton_method_added, the frozen
# check on def, backtrace labels, undef messages, @@var in class << self — also on clone / dup copies. vs ruby.
o = Object.new
def o.singleton_method_added(m) = (puts "added #{m}" unless m == :singleton_method_added)
def o.g = 1
s = o.singleton_class
p s.attached_object.equal?(o), s.to_s.sub(/0x\h+/, "X")
c = o.clone
def c.h = 2
p c.singleton_class.attached_object.equal?(c), c.singleton_class.attached_object.equal?(o), c.h, c.g
d = o.dup
p d.singleton_methods, (d.singleton_class.attached_object.equal?(d))
f = Object.new; f.singleton_class; f.freeze
begin; def f.x = 1; rescue => e; p e.class, e.message.sub(/0x\h+/, "X"); end
begin; f.singleton_class.define_method(:y) {}; rescue => e; p e.class; end
class K; def self.boom = raise("b"); class << self; @@cv = 5; def cv = @@cv; end; end
p K.cv, K.singleton_class.attached_object
begin; K.boom; rescue => e; p e.backtrace_locations[0].label; end
begin; K.singleton_class.send(:undef_method, :nope); rescue NameError => e; p e.message; end
begin; String.singleton_class.attached_object.singleton_class.send(:undef_method, :nope2); rescue NameError => e; p e.message; end
begin; Class.new.attached_object; rescue TypeError => e; p e.message.sub(/0x\h+/, "X"); end
xs = Array.new(2000) { x = Object.new; def x.v = 3; x }
p xs.sum(&:v), xs.all? { |x| x.singleton_class.attached_object.equal?(x) }
GC.start
p xs.last.singleton_class.attached_object.equal?(xs.last)
