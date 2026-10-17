# Thread#join limit conversion (negative / huge / #to_f), Thread.kill type check, handle_interrupt Hash, fetch KeyError (2026-10-17)
t = Thread.new { sleep }
p t.join(-1), t.join(-0.1), t.join(-Float::INFINITY), t.join(-(2**64)), t.join(0)
t.kill; t.join
t2 = Thread.new {}; Thread.pass while t2.status
p t2.join(2**64).equal?(t2), t2.join(Float::INFINITY).equal?(t2), (t2.join(:foo) rescue $!.class), t2.join(Struct.new(:to_f).new(0.05)).equal?(t2), t2.join(1r).equal?(t2)
def t = (yield rescue $!)
p t { Thread.kill(nil) }.class, t { Thread.kill(Object.new) }.class
p t { Thread.handle_interrupt(1) {} }, t { Thread.handle_interrupt(RuntimeError => :xx) {} }, t { Thread.handle_interrupt(Object => :never) { 1 } }
p t { Thread.current.fetch(:no_such) }, t { Thread.current.fetch(:no_such, 3) }, t { Thread.current.fetch(:no_such) { |k| k } }
