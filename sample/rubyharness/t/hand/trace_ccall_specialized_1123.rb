# :c_call が組み込みの特殊化された経路（Array#[] / << ・Hash#[]）でも出る。:c_call の間は vm の aref / shl の印も立てて送らせる
class X; def initialize; end; end
class Y; end
ev = []
tp = TracePoint.new(:c_call) { |t| ev << [t.method_id, t.defined_class] }
tp.enable { X.new; Y.new; 1 + 2; [1] << 2; "a" + "b"; 3 < 4; a = [1]; a[0]; {}[1] }
p ev
ev = []
tp = TracePoint.new(:c_call) { |t| ev << [t.method_id, t.defined_class] }
tp.enable { $stdout.sync; format("%d", 1); String(1); rand(0); Hash([]); }
p ev
ev = []
o = Object.new
tp = TracePoint.new(:c_call, :c_return) { |t| ev << [t.event, t.method_id] }
tp.enable { Object.new; [1].map { _1 } }
p ev
tp = TracePoint.new(:c_call) { }
tp.enable { class Hash; def [](k) = :hm; end }
p({}[1])
