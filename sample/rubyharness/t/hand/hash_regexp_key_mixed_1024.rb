# A Regexp key found past another key: the stored Regexp's hash is its #hash, as the searched one's (koruby hashed the
# stored builtin in C, a different number, and missed it — simplecov's minimum_coverage_by_file overrides)
a = %r{\Aapp/payments/}
c = /\Aapp\/payments\//
h1 = {"x" => 1, a => 2}
h2 = {"x" => 1, c => 2}
p h1 == h2, h1.key?(c), h1[c], h2.fetch(a), h1.eql?(h2)
p({1 => 1, a => 2} == {1 => 1, c => 2}, {:s => 1, (1..2) => 3}[(1..2)], {"k" => 1, [1, /a/] => 2}[[1, /a/]])
h = {}
20.times { |i| h["k#{i}"] = i }
h[a] = :re
p h[c], h.delete(c), h.key?(a)
