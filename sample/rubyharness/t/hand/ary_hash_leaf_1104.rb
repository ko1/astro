# Array#hash with leaves hashed in place (2026-11-04): equal contents hash alike, a user #hash element counts as its value,
# nested / recursive arrays, an element whose #hash is not an Integer, and the depth cap.  vs ruby.
class UH; def initialize(v) = @v = v; def hash = @v.hash; def eql?(o) = o.is_a?(UH) && o.v == @v; attr_reader :v; end
class UF; def hash = "nope"; end
a = [1, "a", :b, nil, true, 2.5, 10**30]
p a.hash == a.dup.hash, a.hash == [1, "a", :b, nil, true, 2.5, 10**30].hash, a.hash == [1, "a", :b, nil, true, 2.5].hash
p [UH.new(1), 2].hash == [UH.new(1), 2].hash, [UH.new(1)].hash == [UH.new(2)].hash
h = { [UH.new(3), "x"] => :hit }
p h[[UH.new(3), "x"]], h[[UH.new(4), "x"]]
p [[1, 2], ["a", [3]]].hash == [[1, 2], ["a", [3]]].hash, [[1, 2]].hash == [[2, 1]].hash
r = [1]; r << r
p r.hash == r.hash, [r].hash.is_a?(Integer)
begin; [UF.new].hash; rescue TypeError => e; p e.class; end
deep = 120.times.reduce(1) { |acc, _| [acc] }
deep2 = 120.times.reduce(1) { |acc, _| [acc] }
p deep.hash == deep2.hash
s = Struct.new(:a, :b)
p [s.new(1, "z")].hash == [s.new(1, "z")].hash, { [s.new(1, "z")] => 1 }[[s.new(1, "z")]]
p [:sym, "str".encode("UTF-16LE")].hash == [:sym, "str".encode("UTF-16LE")].hash, ["あ"].hash == ["あ".b].hash
