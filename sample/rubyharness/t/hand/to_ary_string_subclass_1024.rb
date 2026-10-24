# #to_ary is asked of a builtin subclass too: a String subclass that defines it (WEBrick's FormData, whose to_ary lists
# its chained values) converts in Array.try_convert / flatten / flat_map / transpose / multiple assignment
class FD < String
  def initialize(*a) = (super(a.shift); @n = a.empty? ? nil : FD.new(*a))
  def to_ary = (r = []; t = self; while t; r << String.new(t); t = t.instance_variable_get(:@n); end; r)
end
z = FD.new("A", "a")
p Array.try_convert(z), Array(z), [z].flatten, [1].flat_map { z }, [z, z].transpose
a, b = z; p [a, b]
p Array.try_convert("plain"), ["s"].flatten, [{k: 1}].flatten
