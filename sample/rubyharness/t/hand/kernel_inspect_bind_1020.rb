# Kernel#inspect / #to_s reached for a core value through bind_call, an alias or super answer rb_obj_inspect /
# rb_any_to_s (ivars listed), and a core value without its own #inspect (Mutex) lists its ivars too
k = Kernel.instance_method(:inspect); t = Kernel.instance_method(:to_s)
s = Class.new(String).new("ab"); s.instance_variable_set(:@a, 1)
p k.bind_call(s).gsub(/0x\h+/, "X"), k.bind_call([1]).gsub(/0x\h+/, "X"), t.bind_call("a").gsub(/0x\h+/, "X"),
  k.bind_call(1).sub(/:0x\h+/, ":X"), t.bind_call(:a).sub(/:0x\h+/, ":X")
module Kernel; alias_method :__k1020, :inspect; end
p 1.__k1020.sub(/:0x\h+/, ":X")
a = [1]; a.instance_variable_set(:@x, [2]); p k.bind_call(a).gsub(/0x\h+/, "X")
p "a".inspect, 1.inspect, nil.to_s, [1].to_s, "a".match(/a/).inspect, 1.step(3).inspect,
  Object.new.inspect.gsub(/0x\h+/, "X"), (1..2).inspect, :s.inspect, {a: 1}.to_s
m = Thread::Mutex.new; m.instance_variable_set(:@z, 3); p m.inspect.gsub(/0x\h+/, "X")
st = Struct.new(:x).new(1); st.instance_variable_set(:@q, 1); p st.inspect, k.bind_call(st).gsub(/0x\h+/, "X")
md = "a".match(/a/); md.instance_variable_set(:@w, 1); p md.inspect
class S1020 < String; def inspect = "S:" + super; end
p S1020.new("q").inspect
[Class.new, Class.new(String), Class.new(Array), Class.new(Hash), Struct.new(:x), Class.new(Thread::Mutex)].each do |kl|
  o = kl.new; o.instance_variable_set(:@a, 1); o.instance_variable_set(:@b, 2)
  s = k.bind_call(o); p [s.include?("@a=1"), s.include?("@b=2")]
end
