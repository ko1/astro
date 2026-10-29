# Long hash literals are built in chunks (build_hash); rbpdf-font's tables (17k pairs) overflowed a
# thread's 1 MiB C stack (Redmine's issue PDF under puma).  Duplicates, **h and order across chunk borders.
src = "{" + (0...600).map { |i| i % 97 == 0 ? "**{k#{i}: -#{i}, k0: #{i}}" : "k#{i}: #{i}" }.join(", ") + "}"
h = eval(src)
p h.size, h.values.sum, h.first(3), h.to_a.last(2), h[:k0], h.keys.index(:k0)
dup = eval("{" + (0...700).map { |i| "\"s#{i % 300}\" => #{i}" }.join(", ") + "}")
p dup.size, dup["s0"], dup["s299"], dup.keys.first(2), dup.keys.all?(&:frozen?)
big = eval("{" + (1..17720).map { |i| "#{i} => #{i * 3}" }.join(", ") + "}")
p big.size, big[1], big[17720], big.keys[256], big.keys[257]
p Thread.new { eval("{" + (1..17720).map { |i| "#{i} => [#{i}]" }.join(", ") + "}").size }.value
def kw(**k) = [k.size, k[:a0], k[:a299]]
p eval("kw(" + (0...300).map { |i| "a#{i}: #{i}" }.join(", ") + ")")
p eval("{" + (0...257).map { |i| "x#{i}: #{i}" }.join(", ") + "}").size, eval("{" + ("a: 1, " * 256) + "b: 2}")
