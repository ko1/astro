# A block written at a file's top level under `using` (sequel's specs: `using` inside a top-level `if`) keeps the
# refinements when a method of another set reifies it (minitest's describe / it: class_eval, define_method)
def call_it(o, m) = o.send(m)
module SA; refine(Symbol) { def as(x) = [:as, self, x] }; end
def describe(&b) = Class.new.tap { _1.class_eval(&b) }
class Class; def it(n, &b) = define_method(n, &b); end
def plain_blk(&b) = b
if true
  using SA
  k = describe do
    it(:t1) { :x.as(1) }
    def t2 = :y.as(2)
  end
  p call_it(k.new, :t1), call_it(k.new, :t2)
  k3 = Class.new; k3.it(:t3) { :z.as(3) }
  p call_it(k3.new, :t3)
  p plain_blk { :w.as(4) }.call
end
b = plain_blk { :v.respond_to?(:as) }
p b.call
