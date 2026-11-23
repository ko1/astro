# TracePoint :script_compiled の #path / #lineno / #binding / #self は eval を呼んだ所のもの（koruby は nil だった）。
# 素の eval・binding.eval（prelude の Binding#eval を通る）・instance_eval / class_eval(String)・メソッドの中の eval
ev = []
tp = TracePoint.new(:script_compiled) do |x|
  ev << [x.eval_script, x.path, x.lineno, x.binding.class, x.binding.local_variables.sort, x.binding.source_location, x.self.class]
end
aa = 1
def m(s) = eval(s)
tp.enable do
  bb = 2
  eval("1 + 1")
  binding.eval("2")
  Object.new.instance_eval("3")
  String.class_eval("4")
  m("5")
end
ev.each { p _1 }
