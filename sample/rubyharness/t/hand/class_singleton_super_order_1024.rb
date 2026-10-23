# the namespace of `class A::B < S` is checked before the superclass (CRuby): a missing / private / non-module
# A wins over "can't make subclass of singleton class"
def t
  yield
rescue Exception => e
  p [e.class, e.message]
end
o = Object.new
module P; class Pri; end; private_constant :Pri; end
X = 3
t { class Nope::S < o.singleton_class; end }
t { class P::Pri::Z < o.singleton_class; end }
t { class X::Z < o.singleton_class; end }
t { class nil::R < o.singleton_class; end }
t { class Q < o.singleton_class; end }
t { class L < nil; end }
