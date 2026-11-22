def try = (yield rescue $!.class)
def mk = proc { |x| return x * 2 }
pr = mk
class DMR; end
DMR.define_method(:m, &pr)
p DMR.new.m(3), pr.lambda?, DMR.new.method(:m).to_proc.lambda?
p try { pr.call(5) }
def h; pr = proc { return 1 }; Class.new.define_method(:m, &pr); pr.call; 2; end
p h
def h2; pr = proc { return 1 }; c = Class.new; c.define_method(:m, &pr); [c.new.m, 3]; end
p h2
def h3; pr = proc { |a, b| [a, b] }; c = Class.new; c.define_method(:m, pr); [c.new.m(1, 2), try { c.new.m(1) }, pr.call(1)]; end
p h3
l = lambda { |x| return x + 1 }
c = Class.new; c.define_method(:l, &l); p c.new.l(1), l.call(2)
c.define_method(:blk) { |x| return x * 10 }; p c.new.blk(4)
p :end
def h9; pr = proc { [1].each { return 5 } }; Class.new.define_method(:m, &pr); pr.call; 2; end
p h9
def try2 = (yield rescue $!.class)
def hy1; pr = proc { |x| return x * 7 }; Class.new.define_method(:m, &pr); [1, 2].each(&pr); 2; end
p hy1
def mky = proc { |x| return x }
pry = mky; Class.new.define_method(:m, &pry)
p try2 { [3].each(&pry) }
def hy2; pr = proc { |x| return x * 7 }; Class.new.define_method(:m, &pr); def yy = yield(4); yy(&pr); 2; end
p hy2
def hy3; pr = proc { |x| return x * 7 }; c = Class.new; c.define_method(:m, &pr); r = c.new.m(2); [r, [1].map(&pr)]; end
p hy3
