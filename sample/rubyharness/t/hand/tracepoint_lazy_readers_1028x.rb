# irb test_type_completor (2026-10-28, x): TracePoint's binding / path / target keys are made when a reader asks —
# each reader still answers for its own event, under allow_reentry and with enable(target:) too
def kz_tl_m(a, b = 2) = a + b
out = []
tp = TracePoint.new(:call, :return, :line, :b_call, :c_call, :raise) do |t|
  next unless t.path == __FILE__
  case t.event
  when :call then out << [:call, t.method_id, t.lineno, t.binding.local_variable_get(:a), t.parameters, t.path.class]
  when :return then out << [:return, t.method_id, t.return_value, t.binding.local_variables]
  when :b_call then out << [:b_call, t.lineno, t.binding.local_variable_defined?(:z), t.parameters]
  when :c_call then out << [:c_call, t.method_id, t.binding] if t.method_id == :upcase
  when :raise then out << [:raise, t.raised_exception.message, t.binding.receiver.class]
  when :line then out << [:line, t.lineno] if t.lineno > 20
  end
end
tp.enable do
  kz_tl_m(1)
  [5].each { |z| z }
  "ab".upcase
  begin; raise "boom"; rescue; end
end
out.each { |e| p e }
p tp.inspect

seen = []
tp2 = TracePoint.new(:call) { |t| seen << [t.method_id, t.binding.local_variable_get(:a)] }
tp2.enable(target: method(:kz_tl_m)) { kz_tl_m(7); [1].map { kz_tl_m(8) } }
p seen

nest = []
inner = TracePoint.new(:call) { |t| nest << [:inner, t.method_id, t.binding.local_variable_get(:a)] }
outer = TracePoint.new(:line) do |t|
  if t.path == __FILE__ && t.lineno == 39 && nest.empty?
    TracePoint.allow_reentry { inner.enable { kz_tl_m(3) } }
    nest << [:outer, t.lineno, t.binding.local_variable_get(:w), t.path == __FILE__]
  end
end
w = 9
outer.enable { w += 1
  w += 1 }
p nest

evs = []
TracePoint.new(:script_compiled) { |t| evs << [t.event, t.eval_script] }.enable { eval("1 + 1") }
p evs
begin; tp.binding; rescue => e; p [e.class, e.message]; end
begin; tp.path; rescue => e; p [e.class, e.message]; end
n = 0
TracePoint.new(:call) { |t| n += t.lineno }.enable { i = 0; while i < 20_000; kz_tl_m(1); i += 1; end }
p n
