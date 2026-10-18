# Fiber#transfer to a fiber below on the C stack (stack smash before), 'attempt to transfer to a resuming fiber'.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
t(:basic) { ary = []; f2 = nil; f1 = Fiber.new { ary << f2.transfer(:foo); :ok }; f2 = Fiber.new { ary << f1.transfer(:baz); :ng }; [f1.transfer, ary] }
t(:resuming) { f2 = nil; f1 = Fiber.new { f2.resume }; f2 = Fiber.new { f1.transfer }; f1.resume }
t(:three) { log = []; f1 = f2 = f3 = nil
  f1 = Fiber.new { log << 1; log << f2.transfer(:a); log << :f1end; :r1 }
  f2 = Fiber.new { |x| log << x; log << f3.transfer(:b); :r2 }
  f3 = Fiber.new { |x| log << x; f1.transfer(:c) }
  [f1.transfer, log, f2.alive?, f3.alive?] }
t(:back_to_mid) { log = []; f1 = f2 = f3 = nil
  f1 = Fiber.new { f2.transfer; log << :f1; :r1 }
  f2 = Fiber.new { log << f3.transfer(:x); f1.transfer; :r2 }
  f3 = Fiber.new { f2.transfer(:y); :r3 }
  [f1.transfer, log] }
