# Range#to_a / last(n) / for-in go through a redefined Range#each (CRuby counts in C only while it is the builtin).
p (1..10).to_a, (1..10).last(3), ("a".."e").last(2), (1.0..2.0).last
a = []; for i in 1..3 do a << i end; p a
class Range
  alias __orig_each each
  def each(&b) = [1, 2, 3, 4, 5].each(&b)
end
p (1..10).to_a, (1..10).last(3), (1..10).entries, (1..10).first(2), (1..10).last, (..10).last(2)
a = []; for i in 1..3 do a << i end; p a
class Range
  alias each __orig_each
end
p (1..4).to_a, (1..4).last(2)
a = []; for i in 1..3 do a << i end; p a
