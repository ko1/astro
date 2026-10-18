# an empty `**h` passed to a block is dropped and the rest is not auto-splatted (CRuby's kw_splat); GC.config's default key
def a(arg, kw)
  r = []
  r << (yield arg)
  r << (yield arg, **kw)
  r << (yield arg, kw)
  r
end
p a([1, 2, 3], {}) { |a1, a2 = 0| [a1, a2] }
p a([1, 2, 3], {}) { |a1| a1 }
p a([1, 2, 3], { k: 1 }) { |a1, a2 = 0| [a1, a2] }
def b(*x) = yield(*x, **{})
p b([1, 2]) { |p1, p2| [p1, p2] }
def c(**kw) = yield(**kw)
p c(k: 1) { |x| x }, c { |*x| x }, c { |x, y = 0| [x, y] }
def d(*a, **kw) = yield(*a, **kw)
p d([1, 2]) { |x, y| [x, y] }, d([1, 2], z: 3) { |x, y| [x, y] }
p GC.config[:rgengc_allow_full_mark], GC.config(rgengc_allow_full_mark: nil)[:rgengc_allow_full_mark]
GC.config(rgengc_allow_full_mark: true)
