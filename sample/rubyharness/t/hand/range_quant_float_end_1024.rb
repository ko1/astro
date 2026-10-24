# any? / all? / none? / find on a range that is not Integer..Integer walk #each and stop at the answer: 0..Infinity is
# fine (ActiveSupport's many? test; koruby built the range's to_a first and raised "can't iterate from Integer")
inf = 1.0 / 0
r = 0..inf
p r.any? { |x| x > 3 }, r.find { |x| x * x > 50 }, r.all? { |x| x < 5 }, r.none? { |x| x == 2 }, r.any?
p (1..10**20).any? { |x| x > 5 }, ("a".."e").any?("c"), ("a".."e").find { _1 > "b" }, ("a".."c").all?(String)
p (0..2.5).any? { |x| x == 2 }, (0..2.5).none?(3), ((1.5..3).any? rescue [$!.class, $!.message])
p (1...1).any?, (3..1).all? { false }, (1..3).find(-> { :none }) { _1 > 5 }
