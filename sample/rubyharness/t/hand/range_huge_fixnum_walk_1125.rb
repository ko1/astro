# Fixnum の巨大な範囲（1..2**40）のブロック付き count / sort_by / each_cons ほかが #each を歩く（todo「巨大な値の引数」8、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { (1..2**40).count { |x| break x if x > 3; false } }
t { (1..2**40).count { |x| x > 3 ? (break 9) : true } }
t { (1..2**40).sort_by { |x| break 5 } }
t { (1..2**40).each_cons(2) { |a| break a } }
t { (1..2**40).each_slice(3) { |a| break a } }
t { (1..2**40).each_with_index { |a, i| break [a, i] if i == 3 } }
t { (1..2**40).take_while { |x| break 8 } }
t { (1..2**40).find { |x| x == 5 } }
t { (1..2**40).find_index { |x| x == 5 } }
t { (1..2**40).any? { |x| x == 5 } }
t { (1..2**40).all? { |x| x < 5 } }
t { (1..2**40).first(3) }
t { (1..2**40).take(3) }
t { (1..2**40).each_slice(2).first(2) }
t { (1..2**40).each_cons(2).first(2) }
t { (1..2**40).each_with_index.first(2) }
t { (1..5).count { |x| x.odd? } }
t { (1..5).sort_by { |x| -x } }
t { (1...2**20+2).each_cons(2).first(1) }
