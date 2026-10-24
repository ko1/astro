# `return` in a parameter default (sequel: def clone(opts = nil || (return self))) returns from the method on every
# call path (fcall, a receiver send through the per-argc entry, keyword defaults), and a raise in one has the frame
def m(a = nil || (return :early)) = [:body, a]
p m, m(1)
def m2(a, b = a || (return :none), c: nil || (return :kw)) = [a, b, c]
p m2(nil), m2(1), m2(1, 2, c: 3)
class X; def clone(opts = nil || (return self)) = :cloned; end
x = X.new; p x.clone.equal?(x), x.clone(1)
l = ->(a = nil || (return :lam)) { a }
p l.call, l.call(6)
def m3(*r, k: nil || (return [:k, r])) = [:body3, r, k]
p m3(1, 2), m3(k: 1)
p :end
def r1(a = nil || raise("in default")) = a
class Q; def r2(a = nil || raise("q")) = a; def r3(k: nil || raise("kw")) = k; end
[-> { r1 }, -> { Q.new.r2 }, -> { Q.new.r3 }].each do |f|
  f.call
rescue => e
  p [e.message, e.backtrace[0..1].map { _1.sub(/^.*?:(\d+):/, 'L\1:') }]
end
