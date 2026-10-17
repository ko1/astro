# Differences CRuby's test/ruby found (2026-10-17): Data (no Data.new, member checks, keyword errors, dup frozen,
# inspect of non-identifier members, a NUL in a member name), Integer (-2**62 div / divmod -1, a huge negative bit
# offset), pack / unpack "U" (Bignum range, the 5 / 6-byte forms, malformed input)
def t
  r = yield
  p r
rescue Exception => e
  puts "#{e.class}: #{e.message}"
end

t { Data.new }
t { Data.define(0) }
t { Data.define(:x=) }
t { Data.define(:x, :x) }
t { Data.define(:foo, "foo") }
t { Data.define(:foo, keyword_init: true) }
D = Data.define(:foo, :bar)
s = D.new(foo: 1, bar: 2)
t { [D.respond_to?(:define), Data.respond_to?(:new), D.respond_to?(:new)] }
t { D.define }
t { D.new(x: 1, y: 2) }
t { D.new(foo: 1, bar: 2, baz: 3) }
t { D.new(foo: 1, baz: 3) }
t { D.new(foo: 1, bar: 2, baz: 3, q: 4) }
t { s.with(foo: 1, bar: 2, baz: 3, quux: 4) }
t { s.with(baz: 1) }
t { D.new(1, 2, 3) }
t { D.new(1) }
t { [s.dup.frozen?, s.clone.frozen?, s.dup == s] }
class E < D; end
t { [E.new(3, 4), D[5, 6]] }
t { Data.define(:b?, :@a, :Ab, :"résumé", :_x, :"a b", :"a\0").new(1, 2, 3, 4, 5, 6, 7) }
t { Struct.new(:b?, :@a).new(1, 2) }
t { Data.define(:"a\0").new(1).send(:"a\0") }

m = -2**62
t { [m.div(-1), m.divmod(-1), m / -1, m % -1, (m.div(-1)).class] }
b = 2**200
t { [b[-(2**62 + 2)], b[-3, 2], b[-3, 4], (-b)[-3, 4], 5[-3, 4], (-5)[-2, 4], b[-1], b[-3..1]] }

t { [0x7f, 0x80, 0x800, 0x10000, 0x10ffff, 0x110000, 0x200000, 0x4000000, 0x7fffffff].map { |v| x = [v].pack("U"); [x.bytesize, x.unpack1("U")] } }
t { [2**64].pack("U") }
t { [-1].pack("U") }
["\x80", "\xC3\x41", "\xC0\x80", "\xE0\x80\x80", "\xFE", "\xC3", "a\xC3\xA9b"].each { |x| t { x.b.unpack("U*") } }
