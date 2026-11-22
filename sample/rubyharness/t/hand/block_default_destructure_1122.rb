# block parameter defaults with destructuring and *rest read the earlier parameters (CRuby: the destructured ones are still nil there)
def t = (yield rescue [$!.class, $!.message])
p t { [[[1, 2], 3]].map { |(a, b), c = (a + b), *r| [a, b, c, r] } }
p t { [[[1, 2]]].map { |(a, b), c = (a + b), *r| [a, b, c, r] } }
p t { proc { |(a, b), c = (a * 10), *r| [a, b, c, r] }.call([5, 6]) }
p t { proc { |a, b = (a + 1), *r, d| [a, b, r, d] }.call(1, 2) }
p t { proc { |a, b = (a + 1), *r, d| [a, b, r, d] }.call(1) }
p t { proc { |(x, y), z = x, *r| [x, y, z, r] }.call([1, 2], nil, 9) }
p t { [[1, [2, 3]]].each { |a, (b, c), d = (b + c), *rest| p [a, b, c, d, rest] } ; 0 }
