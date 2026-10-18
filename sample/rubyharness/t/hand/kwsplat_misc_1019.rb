# an empty **h next to a literal / &:sym block and in x[**h] is no argument; define_method with keywords checks the
# positional count; ruby2_keywords' warnings (post arguments, another module's method)
class TK
  define_method(:f4) { |str: "foo", num: 424242| [str, num] }
  define_method(:f5) { |str: "foo", num: 424242, **h| [str, num, h] }
  define_method(:f6) { |a, k: 1| [a, k] }
  define_method(:f7) { |*a, k: 1| [a, k] }
end
t = TK.new
h = {str: "x"}
[-> { t.f4("string") }, -> { t.f5("string") }, -> { t.f4(**h) }, -> { t.f4(h) }, -> { t.f5({a: 1}) },
 -> { t.f6(1) }, -> { t.f6(1, k: 2) }, -> { t.f6 }, -> { t.f6({k: 3}) }, -> { t.f6(1, {k: 3}) }, -> { t.f7(1, 2, k: 3) }, -> { t.f7({k: 3}) }].each do |f|
  p (f.call rescue [$!.class, $!.message])
end
kw = {}; h = {a: 1}
o = Object.new; def o.[](*a) = a; def o.x(*a) = a
p o[**kw], o[1, **kw], o[**h], o[k: 1], o.x(**kw), o[**{}]
def a1(*a, &b) = [a, b.class]
def k1(*a, **kw, &b) = [a, kw, b.class]
h = {}; g = {z: 1}
o = Object.new; def o.a1(*a, &b) = [a, b.class]
pr = proc {}
p a1(**h) { }, a1(1, **h) { }, a1(**g) { }, a1(**nil, &:x), a1(1, **nil, &:x), a1(**h, &pr), a1(k: 1, **h) { }
p o.a1(**h) { }, o.a1(**h, &:x), o.a1(1, **h, &pr), o.a1(**g, &pr)
p k1(**h) { }, k1(1, **g) { }, k1(**g, &pr), k1(1, k: 2, **h, &:x)
def a0(&) = nil
p a0(**nil, &:block), a0(**h) { }
r = [1, 2].each_slice(1, **h).to_a rescue $!
p r
def b(*a, b) = 1
p singleton_class.send(:ruby2_keywords, :b)
->(*a, b){}.ruby2_keywords
class P1; def m(*a) = a; def n(*a, k:) = 1; end
class Q1 < P1; ruby2_keywords :m; ruby2_keywords :n rescue p $!; end
class P1; ruby2_keywords :n; end
p (P1.send(:ruby2_keywords, :zz) rescue $!.class)
