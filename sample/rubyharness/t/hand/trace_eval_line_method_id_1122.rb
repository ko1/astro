# メソッドの中の eval(String) の :line / :call などの #method_id / #defined_class は、eval が走るスコープのメソッドのもの（koruby は nil だった）
class KzEv
  def m = eval("__LINE__")
  def blk = [1].map { eval("2") }
  def nested = eval('eval("3")')
  def keep = binding
  def self.cm = eval("4")
end
def tr(*evs)
  out = []
  tp = TracePoint.new(*evs) { |x| out << [x.event, x.method_id, x.defined_class] if x.path.start_with?("(eval") }
  tp.enable { yield }
  out.uniq
end
o = KzEv.new
p tr(:line) { o.m }
p tr(:line) { o.blk }
p tr(:line) { o.nested }
b = o.keep
p tr(:line) { b.eval("5") }
p tr(:line) { KzEv.cm }
p tr(:line) { o.instance_eval("6") }
seen = []
set_trace_func proc { |ev, file, _l, id, _b, klass| seen << [ev, id, klass] if file.start_with?("(eval") && ev == "line" }
o.m
set_trace_func(nil)
p seen.uniq
