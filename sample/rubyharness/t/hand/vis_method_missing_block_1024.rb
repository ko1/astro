# A private / protected method called with a receiver goes to a user #method_missing WITH the block, and so does
# public_send of one (hashie: `mash.test { }` meets Kernel#test); without one the NoMethodError is as CRuby's
class M
  def method_missing(n, *a, &b) = [n, a, b&.call(1)]
  def respond_to_missing?(*) = true
end
m = M.new
p m.test { |v| v + 1 }
p m.puts(1) { |v| v + 2 }
p m.foo { |v| v + 3 }
p m.send(:test) { 0 } rescue p $!.class
p m.public_send(:test) { |v| v + 4 }
def chk
  yield
rescue NoMethodError => e
  p [e.message, e.name, e.receiver.class, e.backtrace[0..1]]
end
chk { 1.public_send(:puts, 2) }
class Pr; protected def pm = 1; end
chk { Pr.new.public_send(:pm) }
chk { Object.new.public_send(:test) { } }
class MP; def method_missing(n, *a, &b) = [:mm, n, a, b&.call]; private def sec = 1; end
p MP.new.public_send(:sec, 9) { :blk }
p MP.new.sec { :blk2 }
