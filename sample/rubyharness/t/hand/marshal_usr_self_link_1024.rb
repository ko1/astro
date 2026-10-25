# Marshal.load of a marshal_dump object whose payload links back to it (an AR association and its proxy) (2026-10-24).
class Assoc
  attr_reader :proxy, :name
  def initialize(name) = (@name = name; @proxy = Proxy.new(self))
  def marshal_dump = [@name, @proxy]
  def marshal_load(a) = (@name, @proxy = a)
end
class Proxy
  attr_reader :assoc
  def initialize(a) = (@assoc = a)
end
a = Marshal.load(Marshal.dump(Assoc.new("comments")))
p a.name, a.proxy.class, a.proxy.assoc.equal?(a)
h = { a: Assoc.new("x") }
r = Marshal.load(Marshal.dump([h, h[:a]]))
p r[0][:a].equal?(r[1]), r[1].proxy.assoc.equal?(r[1])
class NoLoad; def marshal_dump = 1; end
d = Marshal.dump(NoLoad.new)
NoLoad.send(:define_method, :marshal_dump) { 1 }
p((Marshal.load(d) rescue $!.class))
p Marshal.load(Marshal.dump(Rational(1, 3))), Marshal.load(Marshal.dump(Complex(1, 2)))
