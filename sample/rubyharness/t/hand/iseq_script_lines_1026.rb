RubyVM.keep_script_lines = true
eval("def foo; end\n", binding, "x.rb(irb)", 1)
eval("def bar\n 1\nend", binding, "y.rb", 1)
eval("def baz; end\n\n", binding, "z.rb", 5)
p RubyVM::InstructionSequence.of(method(:foo)).script_lines
p RubyVM::InstructionSequence.of(method(:bar)).script_lines
p RubyVM::InstructionSequence.of(method(:baz)).script_lines
p RubyVM::InstructionSequence.of(proc{}).script_lines
pr = eval("proc { 1 }")
p RubyVM::InstructionSequence.of(pr).script_lines
p RubyVM::InstructionSequence.compile("a\nb\n").script_lines
RubyVM.keep_script_lines = false
p RubyVM::InstructionSequence.of(method(:foo)).script_lines
eval("def q; end", binding, "q.rb")
p RubyVM::InstructionSequence.of(method(:q)).script_lines
