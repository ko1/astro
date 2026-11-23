# C のメソッドが投げた例外の :raise は、その C のメソッドのフレームで出る（method_id / defined_class が :fetch / Hash、
# 行は呼んだ所）。以前は rescue 節が代わりに出し、method_id は nil、行は rescue の行だった
def m = {}.fetch(:x)
def m2(a) = a.fetch(9)
ev = []
tp = TracePoint.new(:raise) { |t| ev << [t.method_id, t.defined_class, t.lineno, t.raised_exception.class] }
tp.enable do
  begin; m; rescue KeyError; end
  begin; [1].fetch(9); rescue IndexError; end
  begin; m2([1]); rescue IndexError; end
  begin; raise "x"; rescue; end
  begin; 1 / 0; rescue ZeroDivisionError; end
  x = (Hash.new.fetch(:q) rescue :r)
  ev << x
end
p ev
ev = []
tp = TracePoint.new(:raise, :c_return) { |t| ev << [t.event, t.method_id] if t.method_id == :fetch }
tp.enable { begin; m; rescue KeyError; end }
p ev
