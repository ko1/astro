# coerce_failed shows a Symbol / Float by inspect
p((1 + :foo rescue $!), (1 & :foo rescue $!), (1.0 + :a rescue $!), (1r + :a rescue $!), (1 & 1.2 rescue $!), (2**70 + :a rescue $!), (1 + "s" rescue $!))

a = Class.new(Numeric) { def coerce(x); nil; end }.new
p (-a rescue $!.class), (1 <=> a), ((1 <= a) rescue $!.class)
p (Numeric.new.quo(1) rescue $!.class)
x = Class.new { def coerce(a) [self, a]; end; def %(a) self; end }.new
p (12.remainder(x) rescue $!.message.sub(/#<.*>/, "X"))

# step
p (1.step(10, 1, 0) { } rescue $!), (1.step(10, 0) rescue $!), (1.step(by: 0.0) rescue $!), (4.2.step(by: -0.0) rescue $!)
p 10.step(by: -1.0).first(4), 10.step(nil, -1.0).first(4)
r = []; 10.step(by: -1.0) { |v| r << v; break if r.size == 4 }; p r
r = []; 10.step(by: -1.0).each { |v| r << v; break if r.size == 3 }; p r
p 1.0.step(by: 0.5).size

# Integer % Rational / Complex, and the / and % coerce messages
p 1 % 2.5r, (2**70) % 3r, -7 % 2r, (1 % nil rescue $!), (7 % Complex(1) rescue $!.class)
p((1 / :a rescue $!), (7 % :b rescue $!), (7 / 2.5r))
