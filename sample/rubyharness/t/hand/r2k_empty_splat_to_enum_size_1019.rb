# a ruby2_keywords Hash emptied before it is splatted is dropped (like **{}); to_enum's size block gets the args
class O
  def opt(arg = :opt) = arg
  def r(*a) = a
  def kw(*a, **k) = [a, k]
  ruby2_keywords def clear_opt(*args) = (args.last.clear; opt(*args))
  ruby2_keywords def clear_r(*args) = (args.last.clear; r(*args))
  ruby2_keywords def keep_r(*args) = r(*args)
  ruby2_keywords def keep_kw(*args) = kw(*args)
  ruby2_keywords def yield_it(*args) = (args.last.clear; [1].map { |_| ->(*x) { x }.call(*args) })
end
o = O.new
p o.clear_opt(a: 1), o.clear_r(a: 1), o.keep_r(a: 1), o.keep_kw(1, a: 1), o.yield_it(a: 1)
p o.clear_r(1, {})

c = Object.new
m = ->(*args) { args }
p c.to_enum(:each, **{}, &m).size, c.to_enum(:each, a: 1, &m).size, c.to_enum(:each, 1, 2, &m).size
p c.to_enum(:each) { 42 }.size, [1, 2].each_with_object([]).size
