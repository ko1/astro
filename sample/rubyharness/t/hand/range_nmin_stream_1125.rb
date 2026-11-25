# 巨大な Integer の範囲の min(n) / max(n) { cmp } は流し読み（break で止まる）（todo「巨大な値の引数」、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { (1..2**40).min(2) { |a, b| break 7 } }
t { (1..2**40).max(2) { |a, b| break 7 } }
t { (1..2**40).min(0) { |a, b| break 7 } }
t { (1..2**40).min(-1) { |a, b| break 7 } }
t { (1..5).min(2) { |a, b| b <=> a } }
t { (1..5).max(2) { |a, b| b <=> a } }
t { (1..5).min(9) { |a, b| a <=> b } }
t { (1..).min(2) { |a, b| a <=> b } }
