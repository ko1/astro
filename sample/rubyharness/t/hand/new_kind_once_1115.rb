# Klass.new through one site: String / Array / Hash (and subclasses), Struct classes, plain classes, changes in between
def mk(k, *a, **kw) = kw.empty? ? k.new(*a) : k.new(*a, **kw)

4.times do
  s = String.new(capacity: 64)
  s << "ab"
  p s, s.encoding, String.new.encoding, String.new("x", encoding: "ASCII-8BIT").encoding
  p Array.new(3), Array.new(2, 1), Array.new(2) { |i| i * 2 }, Hash.new(5)[:x], Hash.new { |h, k| k.to_s }[:y], Hash.new(capacity: 8)
end

class MyS < String; end
class MyA < Array; def initialize(*a) = super; end
class MyH < Hash; end
3.times { p MyS.new("q").class, MyS.new(capacity: 3).class, MyA.new(2, 0), MyA.new(2, 0).class, MyH.new(1)[:z], MyH.new.class }

St = Struct.new(:a, :b)
Kw = Struct.new(:a, :b, keyword_init: true)
D = Data.define(:x)
class P; attr_reader :v; def initialize(v = 0) = @v = v; end
sites = [String, Array, Hash, MyS, St, P, St, String, P, Kw, D, Object, Class, Module, Range, Exception]
3.times do
  sites.each do |k|
    o = case k.name
        when "Kw" then k.new(a: 1, b: 2)
        when "D" then k.new(x: 1)
        when "St" then k.new(1, 2)
        when "P" then k.new(3)
        when "Range" then k.new(1, 2)
        when "Exception" then k.new("m")
        else k.new
        end
    p [k, o.class, (o.is_a?(Module) || k == P || k == Object) ? :obj : o]
  end
end
p mk(String, capacity: 4), mk(String, "abc"), mk(St, 1), mk(Kw, a: 1), mk(P, 9).v, mk(Array, 2, 3), mk(Hash)

# the same site before and after a `def self.new` / an undef / an initialize redefinition
def site(k) = k.new
class Q; def initialize = @z = 1; end
p site(Q).instance_variables, site(String), site(St).to_a
class Q; def initialize = @y = 2; end
def St.new(*) = :st_new
class << MyS; undef_method :new; end
p site(Q).instance_variables, site(St)
begin
  site(MyS)
rescue NoMethodError => e
  p e.class
end
def String.new(*) = :str_new
p site(String), String.new(capacity: 1)
class << String; remove_method :new; end
p site(String), String.new(capacity: 1).encoding

[Integer, Float, Symbol, NilClass, Comparable].each do |k|
  begin
    site(k)
  rescue NoMethodError => e
    p [k, e.class]
  end
end
