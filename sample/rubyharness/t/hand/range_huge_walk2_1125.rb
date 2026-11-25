# 巨大な Fixnum の範囲のブロック付き min / max / minmax / uniq が #each を歩く（todo「巨大な値の引数」8、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { (1..2**40).min { |a, b| break 7 } }
t { (1..2**40).max { |a, b| break 7 } }
t { (1..2**40).minmax { |a, b| break 7 } }
t { (1..2**40).uniq { |a| break 7 } }
t { (1..2**64).min { |a, b| break 7 } }
t { (1..5).min { |a, b| b <=> a } }
t { (1..5).max(2) { |a, b| b <=> a } }
t { (1..5).minmax { |a, b| b <=> a } }
t { (1..5).uniq { |a| a % 2 } }
t { (1..).min { |a, b| a <=> b } }
t { (..5).max { |a, b| a <=> b } }
