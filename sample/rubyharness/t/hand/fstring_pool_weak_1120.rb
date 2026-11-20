# -str entries nobody holds go away with their String; held ones, literals' and symbols' stay the same object.
kept = (0...200).map { |i| -"kept-#{i}" }
ids = kept.map(&:object_id)
lit = -"a literal"
sym_names = %i[alpha beta gamma].map(&:name)
sym_ids = sym_names.map(&:object_id)
20.times do |r|
  5_000.times { |i| -"tmp-#{r}-#{i}" }
  GC.start
  h = { "tmp-#{r}-1" => 1 }                      # a Hash key shares / makes an entry again
  x = -"tmp-#{r}-1"
  raise "frozen" unless x.frozen? && x == "tmp-#{r}-1"
end
p kept.each_with_index.all? { |s, i| s.equal?(-"kept-#{i}") && s.object_id == ids[i] }
p lit.equal?(-"a literal"), (-"a literal").frozen?
p %i[alpha beta gamma].map(&:name).map(&:object_id) == sym_ids
a = -("dyn" + "amic"); b = -("dyn" + "amic")
p a.equal?(b), a
require "json"
k1 = JSON.parse('{"some_key": 1}').keys.first
GC.start
k2 = JSON.parse('{"some_key": 2}').keys.first
p k1 == k2, k1.frozen?
s = "x".freeze; t = -s
p t.equal?(s) || t == s
p (0...1000).map { |i| -"n#{i % 10}" }.uniq.size
p ObjectSpace.each_object(String).count { |z| z.start_with?("kept-") } >= 200
