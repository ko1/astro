# More old -> young stores than a generational GC's remembered set holds (131,072): the overflow heap walk
# re-pushed nothing while its flag was still set, and the next minor left the young values at stale addresses
# (copy_gen ran away in rspec-support's tokens_by_line_number on mail's 33,245-line parser, 10/30).
# Under BARUBY_GC_STRESS the heap is copied every 64 allocations, so N is cut (the output does not depend on N).
N = ENV.key?('BARUBY_GC_STRESS') ? 3_000 : 150_000
class Holder
  def initialize(i) = @i = i
  def box = (@box ||= [@i, "v#{@i}"])
end
hs = Array.new(N) { |i| Holder.new(i) }
GC.start                                   # promote the holders
hs.each(&:box)                             # one young Array per old holder
junk = nil
4.times { 30_000.times { |j| junk = [j, j.to_s] } }   # several minors after the overflow
p hs.each_with_index.count { |h, i| b = h.box; !(b.is_a?(Array) && b[0] == i && b[1] == "v#{i}") }
g = hs.group_by { |h| h.box[0] % 7 }
p [g.size, g.values.sum(&:size) == hs.size, hs.size == N]
p junk.size
