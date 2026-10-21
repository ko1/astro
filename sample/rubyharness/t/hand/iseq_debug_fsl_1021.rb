# RubyVM::InstructionSequence.compile(debug_frozen_string_literal: true): FrozenError names where the literal was made.
opt = { frozen_string_literal: true, debug_frozen_string_literal: true }
str = RubyVM::InstructionSequence.compile('_="foo-1"', "test.rb", "test.rb", 1, **opt).eval
p str, str.frozen?
begin; str << "x"; rescue FrozenError => e; p e.message; end
ary = RubyVM::InstructionSequence.compile("[\n'foo']", "t2.rb", "t2.rb", 5, **opt).eval
begin; ary.first << "x"; rescue FrozenError => e; p e.message; end
plain = RubyVM::InstructionSequence.compile('"bar"', "t3.rb", "t3.rb", 1, frozen_string_literal: true).eval
begin; plain << "x"; rescue FrozenError => e; p e.message; end
s = "baz".freeze
begin; s << "x"; rescue FrozenError => e; p e.message; end
