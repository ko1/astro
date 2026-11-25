# Range#sum のブロック付きで巨大な範囲が止まらない件（todo「巨大な値の引数」1、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { Enumerable.instance_method(:sum).bind_call(1..2**62){|x| break x if x>3; x} }
t { (1..2**64).sum { |x| break x if x > 3; x } }
t { (1..2**40).sum { |x| break x if x > 3; x } }
t { (1..2**62).sum(0.0) { |x| break x if x > 3; x } }
t { (1...2**40).sum(10) { |x| next 0 if x > 3; x } rescue p $! } if false
t { (1..2000000).sum { |x| x % 3 } }
t { (1..2000000).sum(0.5) { |x| 1 } }
t { (1..3).sum { |x| x * 2 } }
t { (1..2**40).sum(0.0) { |x| raise "boom" if x == 5; x } }
t { (1..2**64).sum(1r) { |x| break x if x == 7; x } }
