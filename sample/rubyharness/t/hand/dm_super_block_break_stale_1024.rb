# A `break` in a block given to a define_method'd method that forwards it with `super(*args, &block)`: the call that
# wrote the block takes it, and nothing is left claimed — koruby's define_method boundary swallowed it with the claim
# still set, so the next ordinary `break` (an each in another method) escaped to the top as a LocalJumpError (sequel's
# async_thread_pool + inflections)
class Base; def each(*a) = (yield 1; yield 2; :end); end
module Am
  define_method(:each) { |*args, &block| super(*args, &block) }
end
class D < Base; include Am; end
def first_of(ds) = ds.each { |x| break x * 10 }
def sing(s) = (r = s.dup; [[/s$/, ""], [/x$/, "y"]].each { |(re, rep)| break if r.sub!(re, rep) }; r)
p first_of(D.new), sing("cs"), sing("ab")
p D.new.each { break }
# the body's own break / next / return still end just the method
class E
  define_method(:b0) { break 1 }
  define_method(:b1) { |a| break a + 1 }
  define_method(:b2) { |a, &blk| break blk.call(a) }
  define_method(:n1) { |a| next a * 2 }
  define_method(:r1) { |a| return a * 3 }
end
e = E.new
p e.b0, e.b1(1), e.b2(2) { _1 + 5 }, e.n1(4), e.r1(5)
p [1, 2].map { |x| e.b1(x) }
# a block from further out, forwarded through the method, breaks out of the call that wrote it
class F; define_method(:fwd) { |&b| [7, 8].each(&b); :after }; end
def outer = F.new.fwd { |x| break [:broke, x] }
p outer
p [1, 2].each { |x| break x }
