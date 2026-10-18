# dig passes a **h positionally and reaches a user method_missing; instance_exec keeps a lambda's arity;
# ruby2_keywords with no names / on a C proc / on a frozen proc
c = Object.new
def c.dig(**args) = args
h = {a: 1}; kw = {}
p [c].dig(0, **{}).equal?(c), [c].dig(0, **kw).equal?(c)
p ([c].dig(0, **h) rescue $!.class), ([c].dig(0, a: 1) rescue $!.class)
d = Object.new; def d.dig(*a) = a
p [d].dig(0, **h), [d].dig(0, 1, **h), {k: d}.dig(:k, **h)
S1019 = Struct.new(:x); p S1019.new(d).dig(:x, **h)
c = Object.new; h = {a: 1}
m = ->() { nil }
p (c.instance_exec(1, &m) rescue $!.class), (c.instance_exec(**h, &m) rescue $!.class), (c.instance_exec(a: 1, &m) rescue $!.class), c.instance_exec(**{}, &m), c.instance_exec(&m)
m2 = ->(*a) { a }; m3 = ->(x, y = 2) { [x, y, self.equal?(c)] }
p c.instance_exec(**h, &m2), c.instance_exec(**{}, &m2), c.instance_exec(1, &m3), (c.instance_exec(&m3) rescue $!.class)
p (Class.new.class_exec(1, &m) rescue $!.class), c.instance_exec([1, 2], &->(a) { a }), c.instance_exec([1, 2], &proc { |a, b| [a, b] })
p (Class.new { ruby2_keywords } rescue $!.class), (->(*a){}.freeze.ruby2_keywords rescue $!.class)
d = Object.new; def d.method_missing(_, *a) = a
p [d].dig(0, **{a: 1}), [d].dig(0, **{}).equal?(d)
