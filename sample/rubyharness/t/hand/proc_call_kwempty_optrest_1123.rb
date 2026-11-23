# `pr.call(x, **{})` を任意引数・rest のブロックで受けると autosplat しない（CRuby）
p proc { |a, b = 9| [a, b] }.call([1, 2], **{})
p proc { |a, *r| [a, r] }.call([1, 2], **{})
p proc { |a, b| [a, b] }.call([1, 2], **{})
p proc { |a, b = 9| [a, b] }.call([1, 2])
h = {}
p proc { |a, b = 9| [a, b] }.call([1, 2], **h)
p proc { |a, b = 9| [a, b] }.yield([1, 2], **h)
def y(*a, **k) = yield(*a, **k)
p y([1, 2]) { |a, b = 9| [a, b] }
p proc { |a, b = 9, **kw| [a, b, kw] }.call([1, 2], **{})
p proc { |a, b = 9| [a, b] }.call([1, 2], **{x: 1})
p proc { |a, b = 9| [a, b] }.([1, 2], **{})
p proc { |a, b = 9| [a, b] }[[1, 2], **{}]
p proc { |a, *r| [a, r] }.yield([1, 2], **{})
p proc { |a, b = 9| [a, b] } === [1, 2]
p proc { |a, b| [a, b] }.call([1, 2], **{}, &nil)
p proc { |*r| r }.call([1, 2], **{})
p proc { |a| a }.call([1, 2], **{})
p lambda { |a, b = 9| [a, b] }.call([1, 2], **{})
p proc { |(a, b), c = 9| [a, b, c] }.call([1, 2], **{})
