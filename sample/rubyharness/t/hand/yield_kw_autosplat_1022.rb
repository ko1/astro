# yield with keywords: a block taking keywords that is given keywords (even an empty **h, or a splatted
# ruby2_keywords Hash) does not auto-splat; a block without keywords drops an empty **h and still auto-splats.
def y1(s) = yield(*s)
p(y1([1, Hash.ruby2_keywords_hash({k: 2})]) { |a, k:| [a, k] })
p(y1([[:a, :b], Hash.ruby2_keywords_hash({})]) { |a, b, **| [a, b] })
p(y1([[:a, :b], Hash.ruby2_keywords_hash({c: 1})]) { |a, b, **| [a, b] })
p(y1([[:a, :b]]) { |a, b, **| [a, b] })
def y2 = yield([1, 2], k: 1)
p(y2 { |a, b, k:| [a, b, k] })
def y3 = yield([1, 2], **{})
p(y3 { |a, b| [a, b] })
p(y3 { |a, b, **kw| [a, b, kw] })
def y4(h) = yield([1, 2], **h)
p(y4({}) { |a, b| [a, b] })
def y5 = yield(1, k: 2)
p(y5 { |a, k:| [a, k] })
p(y5 { |*a| a })
def y7k(h) = yield([1, 2], **h)
y7k({}) { |a, b| p [a, b] }
y7k({}) { |a, b, **k| p [a, b, k] }
y7k({z: 1}) { |a, b, **k| p [a, b, k] }
def y8k = yield([1, 2], **{})
y8k { |a, b| p [a, b] }
def y9k = yield(1, **{})
y9k { |a, b| p [a, b] }
# a block that is not simple (an optional param) does not auto-splat once a keyword splat was passed, even empty
def ya(arg, kw)
  r = []
  r << (yield arg)
  r << (yield arg, **kw)
  r << (yield arg, kw)
end
p(ya([1, 2, 3], {}) { |a1, a2 = 0| [a1, a2] })
p(ya([1, 2, 3], a: 1) { |a1, a2 = 0| [a1, a2] })
def ys(s) = yield(*s)
p(ys([[:a, :b], Hash.ruby2_keywords_hash({})]) { |a, b, **nil| [a, b] })
# a Symbol#to_proc block is a send underneath: an empty **h yielded to it goes away, as in a method call
class YC
  def call(*args, **kw) = yield(self, *args, **kw)
end
yc = YC.new
def yc.m(*args) = args
p yc.call(**{}, &:m), yc.call(**{a: 1}, &:m), yc.call({a: 1}, **{}, &:m), yc.call(a: 1, &:m)
p yc.call(**{}, &yc.method(:m).to_proc.then { |pr| ->(o, *a) { pr.call(*a) } })
