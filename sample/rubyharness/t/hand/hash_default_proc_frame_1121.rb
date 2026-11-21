h = Hash.new { |hh, k| raise "x" }
begin; h[:x]; rescue => e; p e.backtrace_locations.map { |l| [l.lineno, l.label] }; end
begin; h.send(:[], :x); rescue => e; p e.backtrace_locations.map { |l| [l.lineno, l.label] }; end
begin; h.fetch(:x) { raise "y" }; rescue => e; p e.backtrace_locations.map { |l| [l.lineno, l.label] }; end
def f(h) = h[:y]
begin; f(h); rescue => e; p e.backtrace_locations.map { |l| [l.lineno, l.label] }; end
g = Hash.new { |hh, k| hh[k] = k.to_s * 2 }
p g[:ab], g
cnt = Hash.new { |hh, k| hh[k] = 0 }
"abcab".each_char { cnt[_1] += 1 }
p cnt
class SubH < Hash; end
s = SubH.new { |hh, k| caller_locations(0).first(2).map(&:label) }
p s[:q]
p Hash.new { |hh, k| [hh.class, k] }[1]
pr = proc { |hh, k| :pr }
h2 = Hash.new(&pr); p h2[:z]
