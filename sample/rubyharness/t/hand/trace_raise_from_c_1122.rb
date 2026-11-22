# :raise だけを trace しても、C のメソッドが起こした例外で :raise が出る（:rescue より先、1 回だけ）
ev = []
tp = TracePoint.new(:raise, :rescue) { |x| ev << [x.event, x.raised_exception.class] }
tp.enable do
  (Integer("z") rescue nil)
  begin; [1].fetch(9); rescue IndexError; end
  begin; raise "r"; rescue; end
end
p ev
