# RubyVM::InstructionSequence.of(proc / method): where the body was written — absolute_path, first_lineno and
# to_a[4][:code_location] — and script_lines nil (ActiveSupport's assert_changes message quotes the lambda's source
# from them; koruby's .of was always nil).  A C method and a non-callable give nil.
pr = -> { 1 + 2 }
def m(a) = a
bl = proc do |x|
  x * 2
end
[pr, method(:m), bl, Object.instance_method(:m)].each do |b|
  i = RubyVM::InstructionSequence.of(b)
  p [i.class, i.script_lines, i.absolute_path == File.expand_path(__FILE__), i.first_lineno, i.to_a[4][:code_location]]
end
p RubyVM::InstructionSequence.of(method(:puts)), RubyVM::InstructionSequence.of(1)
