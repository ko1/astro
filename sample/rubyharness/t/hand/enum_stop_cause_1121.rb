def try = (yield rescue $!)
e = [1].each; e.next
e1 = try { e.next }; e2 = try { e.next }
p e1.class, e2.class, e2.cause.equal?(e1), e1.cause
g = Enumerator.new { |y| y << 1 }; g.next
f1 = try { g.next }; f2 = try { g.next }
p f2.cause.equal?(f1)
p (0..10).each_cons(2).inspect
p({a: 1, b: 2}.each.size, {a: 1}.each_pair.size)
h = {a: 1}; it = h.each; it.next
p try { h[:b] = 2 }.class
h2 = {a: 1}; s = h2.select { |k, v| h2[:z] = 0 if k == :a; true }
p s.keys
g.rewind; p g.next, try { g.next }.cause
x = Enumerator.new { |y| y << 1; :ret }; x.next; p try { x.next }.result, try { x.next }.result
c = Class.new do
  include Enumerable
  attr_reader :is_lambda
  def each(&block)
    return to_enum unless block
    @is_lambda = block.lambda?
  end
end
e = c.new
e.chain.each(&->{})
p e.is_lambda
e.chain.each(&proc {})
p e.is_lambda
