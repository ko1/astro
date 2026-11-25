# Range#last(n) / #reverse_each / #reverse_each.size は終点が Bignum（始点は Fixnum）でも全要素を作らず、Integer の演算で終点から数える（以前は止まらなかった。11/25）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
mx = 2**63 - 1
t(1) { (1..2**62).last(2) }
t(2) { (1...2**62).last(3) }
t(3) { (1..mx).last(1) }
t(4) { (1..2**62).last(0) }
t(5) { (2**62..2**62).last(5) }
t(6) { (2**62...2**62).last(5) }
t(7) { (2**64..2**64+3).last(10) }
t(8) { (-2**64..2**64).last(2) }
t(9) { (1..2**62).last(-1) }
t(10) { (3..2**62).last(1) }
t(11) { (2**65..2**64).last(2) }
t(12) { (1..2**62).last }
t(13) { (1..2**62).reverse_each.first(2) }
t(14) { (1...2**62).reverse_each.first(2) }
t(15) { (-2**64..2**62).reverse_each.first(3) }
t(16) { a = []; (2**62-2..2**62+1).reverse_each { |x| a << x }; a }
t(17) { a = []; (2**62..2**62-1).reverse_each { |x| a << x }; a }
t(18) { (1..2**62).reverse_each { |x| break x } }
t(19) { (1..2**62).reverse_each.size }
t(20) { (1..2**62).reverse_each.with_index.first(2) }
t(21) { (1..2**62).reverse_each.lazy.map { |x| x * 2 }.first(2) }
t(22) { (1..10).last(3) }
t(23) { (1..10).reverse_each.first(2) }
