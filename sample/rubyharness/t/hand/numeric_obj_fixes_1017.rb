# Float↔Integer rounding at 2**62 and exact comparison, Complex (safe_mul, eql?, redefined ops, parse), Float() / round digits, step, ivar NameError, inspect snapshot (2026-10-17)
require "rbconfig"
x = 4.611686018427388e+18
p x.round, x.ceil, x.floor, x.truncate, x.to_i, (-x).round, (2.0**63).round, (2.0**62 - 1024).round, x.round(0), x.floor(0), 1e19.ceil
p 9.007199254740992e+15 < 9007199254740993, 9007199254740993 > 9.007199254740992e+15, (2**53+1) <=> 2.0**53
p 9007199254740993 == 9.007199254740992e+15, 9.007199254740992e+15 == 9007199254740993, [9007199254740993, 9.007199254740992e+15].max, 9007199254740993 <= 9.007199254740992e+15, 2**53 == 2.0**53, 1 < 1.5, -1 > -1.5, (3 <=> 3.0), (3 <=> Float::NAN), [3, 2.5, 4].sort, 1e300 > 2**62, -1e300 < -(2**62)
def (prec = Object.new).to_int; 2; end
p((0.998.round(prec) rescue $!), (0.998.floor(prec) rescue $!), (0.998.ceil(prec) rescue $!), (0.998.truncate(prec) rescue $!))
p((1.0.round(half: Object) rescue $!))
p((1.0.step(2.0, nil) {} rescue $!.class), (1.0.step(2.0, "0.5") {} rescue $!))
p 2.2250738585072014e-308.round(308), 2.2250738585072014e-308.round(309)
p((Complex(1,2,3) rescue $!.class), (Complex() rescue $!.class))
h = {}; h[Complex(0,0)] = 1; h[Complex(0.0,0.0)] = 2; p h.size, Complex(0,0).hash == Complex(0.0,0.0).hash, Complex(0,0).eql?(Complex(0.0,0.0))
c = Complex(Float::INFINITY, 0); p c * Complex(1, 0), c * Complex(0, 1), c * 1, Complex(1, Float::INFINITY) * Complex(1, 0)
p((Complex("-0.3_3") rescue $!), Complex("1_0+2_0i"), (Complex("1__0") rescue $!.class))
[Object.new, Class.new(Object), ""].each { |o| e = (o.remove_instance_variable(:@foo) rescue $!); p [e.class, (e.receiver.equal?(o) rescue $!), e.name] }
a = Object.new.freeze; p((a.__send__(:initialize_copy, Object.new) rescue $!.class))
b = [].to_enum.freeze; p((b.__send__(:initialize_copy, [].to_enum) rescue $!.class))
p((Object.new.__send__(:initialize_copy, 1) rescue $!.class))
obj = Object.new; evil = Object.new
evil.define_singleton_method(:inspect) { obj.instance_variables.each { |v| obj.remove_instance_variable(v) }; "evil" }
obj.instance_variable_set(:@evil, evil); 3.times { |i| obj.instance_variable_set(:"@v#{i}", i) }
p obj.inspect.sub(/0x\h+/, "")
o2 = Object.new; o2.instance_variable_set(:@a, 1); o2.instance_variable_set(:@s, o2); p o2.inspect.gsub(/0x\h+/, "")
p 1.step(by: nil, to: 3).to_a, (1.step(3, nil) { } rescue $!), (1.step(3, "1") {} rescue $!), Float(([1] * 400).join).round(-390).to_s.size
puts IO.popen([RbConfig.ruby, "-e", %q(class Integer; remove_method :+; def +(o) = 42; end; p Complex(1, 2) + Complex(0, 1))], &:read)
puts IO.popen([RbConfig.ruby, "-e", %q(class Integer; remove_method :*; def *(o) = 42; end; p Complex(1, 2) * Complex(0, 1))], &:read)
