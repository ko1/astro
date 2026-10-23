# Comparable#== of the same object is true without calling #<=> (CRuby's cmp_equal): koruby's answer came from
# an outer fast path, which a refinement anywhere (power_assert's `refine Comparable`, never `using`) switched off.
class L; include Comparable; def <=>(o) = 1; end
x = L.new
o = Object.new
module PA
  refine BasicObject do
    def ==; end
  end
end
p x == x, o == o, 1 == 1
module PA2
  refine Comparable do
    def ==(o) = :refined
  end
end
p x == x
class L2; include Comparable; def <=>(o) = (p :called; 1); end; y = L2.new; p y == y, y.method(:==).call(y), y == L2.new
