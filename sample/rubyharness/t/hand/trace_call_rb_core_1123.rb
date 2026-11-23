# TracePoint の :call / :return だけでも、CRuby が Ruby で書く組み込み（Integer#times）の :call が出る（以前は :c_call も追うときだけ）
def m = nil
ev = []
tp = TracePoint.new(:call) { |t| ev << t.method_id }
tp.enable { 3.times { m } }
p ev
ev = []
tp = TracePoint.new(:call, :return) { |t| ev << [t.event, t.method_id] }
tp.enable { [1, 2].each { m }; 2.times { } ; 1.upto(2) { m } }
p ev
ev = []
tp = TracePoint.new(:return) { |t| ev << [t.method_id, t.return_value] }
tp.enable { 2.times { 7 } }
p ev
