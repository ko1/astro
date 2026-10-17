# defined? asks call arguments / splats / hash pairs, "nil" for empty parens, pooled US-ASCII answers (2026-10-18)
class Foo; def baz(*) = 1; end
f = Foo.new
p defined?(f.baz(x)), defined?(f.baz(1)), defined?(f.baz(*y)), defined?(f.baz(k: z)), defined?(f.baz(**w)), defined?(f.baz(&q))
p defined?([*a]), defined?(itself(*a)), defined?([*itself]), defined?(itself(*itself))
p defined?({a: a}), defined?({a => 1}), defined?({a => a}), defined?({1 => 2}), defined?({**h})
p defined?(()), defined?((())), defined?(p () + 1), defined?(puts(1, 2)), defined?(puts(nope))
x = 1
p defined?(f.baz(x)), defined?(Foo).equal?(defined?(Array)), defined?(Foo).frozen?, defined?(x).encoding, defined?(String).encoding, defined?(@foo = 1).encoding
p defined?(f.baz(f.baz(nope))), defined?(f.baz(f.nope))
