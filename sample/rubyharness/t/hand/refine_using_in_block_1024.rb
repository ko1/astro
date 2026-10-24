# `using` run inside a block (a describe body class_eval'd by minitest-spec) activates for the blocks written after it
# in that body, also once they are define_method'd and called later (hexapdf's Utils / HashRefinement tests)
module U; refine(Integer) { def inch = self * 72 }; refine(Hash) { def value = self }; end
def describe(&b) = Class.new.tap { _1.class_eval(&b) }
class Class; def it(n, &b) = define_method(n, &b); end
k = describe do
  using U
  it(:t1) { 2.inch }
  it(:t2) { x = {}; x.value.equal?(x) }
  it(:t3) { [1, 2].map { _1.inch } }
end
o = k.new
p((o.t1 rescue $!.class), (o.t2 rescue $!.class), (o.t3 rescue $!.class))
k2 = describe { it(:u) { (2.inch rescue :none) } }
p k2.new.u
