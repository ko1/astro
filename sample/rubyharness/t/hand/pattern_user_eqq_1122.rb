# a pattern calls a user-defined / refined #=== of a class or pinned object (`def self.===`, test_pattern_matching test_refinements)
class KzEq; def self.===(o) = o == 42; end
p(case 42; in KzEq then :hit; else :miss; end)
p(case 42; in KzEq(*) then :hit2; else :miss2; end) rescue p $!.class
o = Object.new; def o.===(x) = x.is_a?(String)
p(case "s"; in ^o then :pin; else :nopin; end) rescue p $!.class
r = Struct.new(:a).new(1); def r.===(x) = true
p(case 99; in ^r then :rng; else :norng; end)
p(case 42; when KzEq then :w; else :nw; end)
module KzPRx; class C1; end; class C2; end
  refine C2.singleton_class do; def ===(o) = o.kind_of?(C1); end
end
module KzPRy
  using KzPRx
  def self.t = (case KzPRx::C1.new; in KzPRx::C2 then :refined_hit; else :refined_miss; end)
end
p KzPRy.t
p(case 5; in Integer | Float then :num; end, case [1, :a]; in [Integer, Symbol] then :arr; end)
