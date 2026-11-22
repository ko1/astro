# `pr.call([1, 2], **{})` to a block with keyword params: the empty keywords arrive, so [1, 2] is not auto-splatted (CRuby)
pr = proc { |a, b, **kw| [a, b, kw] }
p pr.call([1, 2], **{}), pr.call([1, 2]), pr.call([1, 2], **{x: 1}), pr.([1, 2], **{})
h = {}
p pr.call([1, 2], **h), pr.yield([1, 2], **h)
def y = yield([1, 2], **{})
p y(&pr), y { |a, b, **kw| [a, b, kw] }
pr2 = proc { |a, b| [a, b] }
p pr2.call([1, 2], **{}), pr2.call([1, 2], **h)
h = {}
[proc { |a, b, **kw| [a, b, kw] }, proc { |a, b| [a, b] }, lambda { |a, **kw| [a, kw] }, proc { |a, k: 1| [a, k] }, proc { |*a| a }].each do |pr|
  p [pr.call([1, 2], **{}), pr.call([1, 2], **h), pr.([1, 2], **h), pr.yield([1, 2], **h), pr[[1, 2], **h], (pr === [1, 2] rescue :err)]
end
