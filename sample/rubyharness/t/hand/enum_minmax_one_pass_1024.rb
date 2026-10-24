# Enumerable#minmax walks #each once, in pairs (CRuby's minmax_i), and never calls the receiver's own #min / #max
# (sequel's Dataset#min(column) took the comparator block as a virtual row: undefined method 'arity' for nil)
class E
  include Enumerable
  def initialize(*a) = @a = a
  def each(&) = @a.each(&)
  def min(*) = raise("min called")
  def max(*) = raise("max called")
end
p E.new(3, 1, 4, 1, 5, 9, 2, 6).minmax, E.new.minmax, E.new(7).minmax, E.new(2, 1).minmax
p E.new("bb", "a", "ccc").minmax { |a, b| a.size <=> b.size }
calls = []
p E.new(5, 3, 8, 1, 9).minmax { |a, b| calls << [a, b]; a <=> b }
p calls
p((E.new(1, "a").minmax rescue [$!.class, $!.message]))
p({a: 2, b: 1}.minmax, (1..0).minmax, [[1, 2], [0, 5]].each_entry.minmax)
