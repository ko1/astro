# #parameters: required keywords first, then optional (sorbet sig check); case/when with a String / Array / Float when-value asks a user object
def foo(a: 1, b:) = 1
p method(:foo).parameters
def bar(x, y = 1, *r, z:, w: 2, k:, **o, &blk) = 1
p method(:bar).parameters
class E; def to_str = "spade"; def ==(o) = (o == "spade"); end
p("spade" === E.new, "club" === E.new)
class E2; def ==(o) = true; end
p("x" === E2.new)
v = E.new
p(case v; when 'club' then 1; when 'spade' then 2; else 3; end)
p(case v; when 'spade' then 2; else 3; end)
s = 'spade'
p(case v; when s then 2; else 3; end)
class A2; def to_ary = [1, 2]; def ==(o) = (o == [1, 2]); end
class F2; def ==(o) = (o == 1.5); end
class N; end
p(case A2.new; when [1, 2] then :a; else :no; end, case F2.new; when 1.5 then :f; else :no; end, case N.new; when "x", [1], 2.5 then :bad; else :ok; end)
p(case "spade"; when "spade" then :s; end, case [1]; when [1] then :ar; end)
p proc { |a: 1, b:, c: 2, d:| }.parameters
