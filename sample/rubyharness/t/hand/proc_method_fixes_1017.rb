# Proc / Method: hash, compose keywords, curry block, LocalJumpError#reason, inspect (2026-10-17)
def t(tag) = (r = yield; puts "#{tag}: #{r.inspect}") rescue puts("#{tag}: #{$!.class}: #{$!.message}")
t(:ar1) { proc {|x, *y, z|}.arity }
t(:ar2) { lambda {|x, *y, z|}.arity }
t(:ar3) { proc {|x, y=1, *z, w|}.arity }
t(:ar4) { proc {|(a, b), c|}.arity }
t(:ar5) { proc {|*a, b, c|}.arity }
t(:par2) { [method(:puts).parameters, method(:print).parameters, method(:p).parameters, "".method(:sub).parameters, [].method(:push).parameters, 1.method(:+).parameters] }
t(:hash) { p1 = proc {}; p2 = p1.dup; [p1.hash == p2.hash, p1 == p2, p1.eql?(p2)] }
def m_nest0(&block) = block
def m_nest(&block) = [m_nest0(&block), m_nest0(&block)]
t(:eq) { a, b = m_nest {}; [a == b, a.equal?(b)] }
t(:lj) { def foo; yield; end; e = (foo rescue $!); [e.class, e.exit_value, e.reason] }
f = ->(**kw) { kw.merge(:a=>1) }; g = ->(kw) { kw.merge(:a=>2) }
t(:comp1) { (f >> g).call(a: 3)[:a] }
t(:comp2) { (f << g).call(a: 3)[:a] }
t(:comp3) { (g << f).call(a: 3)[:a] }
def a(*args, &blk) = blk.call(*args)
t(:as1) { arr = []; a([1,2,3], {}) { |arg1, arg2=0| arr << [arg1, arg2] }; arr }
t(:as2) { arr = []; a([1,2]) { |arg1, arg2=0| arr << [arg1, arg2] }; arr }
def yielder(ary, &b) = b.call(*ary)
t(:it) { "foo".tap { it = it = "bar"; binding.implicit_parameters } }
t(:it2) { "foo".tap { it; binding.implicit_parameters } }
t(:cur) { a2 = lambda {|x, y, &b| b }; b2 = a2.curry[1]; b2.call(2) {}.class }
m1 = method(:Integer)
t(:mcomp) { [(m1 >> ->(x) { x * 2 }).call("21"), (->(**kw) { kw } >> ->(h) { h.size }).call(a: 1, b: 2), (method(:p) << ->(x) { x }).arity] }
t(:hash2) { pr = proc {}; h = pr.hash; GC.start; [pr.hash == h, {pr => 1}[pr.dup]] }
b = lambda {|x, y, &blk| blk.call(x + y) }.curry
c = b.call(2) { raise }
p c.call(3) { |v| v * 10 }

def mnk(**nil) end
def mk2(a, **nil, &b) end
p method(:mnk).inspect.sub(/ \/.*/, ""), method(:mnk).parameters, method(:mk2).inspect.sub(/ \/.*/, ""), method(:mk2).parameters
p eval("class TestCallee; __method__; end"), (class TC2; __method__; end), (module TM2; __method__; end)
def f1 = eval("__method__")
p f1
cx = Class.new { def self.inspect = "X\u{1f431}"; def self.to_s = inspect }
p((Object.new.method(cx) rescue $!.message))
p((Class.new { define_method(cx) {} } rescue $!.message))
p((Object.instance_method(cx) rescue $!.message))
c = Class.new { def foo; end }
def ins(m) = m.inspect.sub(/ \/.*/, "").gsub(/0x\h+/, "X")
c2 = Class.new(c) { private :foo }; p ins(c2.new.method(:foo))
c3 = Class.new(c) { alias bar foo }; p ins(c3.new.method(:bar))
c4 = Class.new(c) { alias bar foo }; o = c4.new; o.singleton_class; p ins(o.method(:bar))
p String.method(:prepend).inspect
c5 = Class.new(String); m = Module.new { def prepend; end; alias prep prepend }; c5.extend(m); c6 = Class.new(c5); p ins(c6.method(:prep))
p ins(c.new.method(:foo)), ins(c.instance_method(:foo)), ins(c2.instance_method(:foo)), 1.method(:clamp).inspect, [].method(:map).inspect
o2 = Object.new; def o2.foo; end; p ins(o2.method(:foo))
p ins(Class.new(c) { public :foo }.new.method(:foo))
