# ISeq.compile(frozen_string_literal:), a reopened String#!= / #== reaches node_neq (2026-10-18)
p RubyVM::InstructionSequence.compile("\"a\".frozen?", frozen_string_literal: true).eval, RubyVM::InstructionSequence.compile("\"a\".frozen?", frozen_string_literal: false).eval, RubyVM::InstructionSequence.compile("__LINE__", "f", "f", 5, frozen_string_literal: true).eval, RubyVM::InstructionSequence.compile("[__LINE__, __FILE__]", "f", "f", 5).eval
class String; undef !=; def !=(*args) = args[0]; end
b = 'b'
p("a" != "b", "a" != b, b != "b")
class Integer; undef !=; def !=(*a) = :ne; end
p(1 != 2)
class Array; def !=(o) = :arr; end
p([1] != [2])
class String; def ==(o) = :eq; end; p("a" != "b", "a" == "b", :a != :b, nil != false)
