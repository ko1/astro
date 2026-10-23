# An Integer range with a Bignum bound is iterated, not materialized: (1...2**224).find stops at the first hit
# (ecdsa's square roots: koruby built the whole array and ran out of memory).  Blockless #each is a lazy Enumerator.
big = 2**100
p (1...big).find { |i| i > 3 }
p (1..big).each_slice(2).first, (1...big).lazy.map { _1 * 2 }.first(2)
p (1...big).detect { _1 == 5 }, (1...big).find_index(4), (1..big).first(3), (1..big).each_with_index.first
p (1...big).include?(7), (1...big).take_while { _1 < 3 }, (1..big).each_cons(2).first
p (1..2**100).each.first(2), (1..2**100).each.next, (1..2**100).each.size
p (2**64...2**64+3).to_a, (2**64..2**64+2).map { _1 - 2**64 }, (2**64..2**64+9).select(&:even?).size, (2**64..2**64+3).each_slice(2).to_a.size
