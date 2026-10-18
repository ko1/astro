# String#undump escapes as CRuby (\\u{} lists, surrogates, \\x two digits, mixed escapes), deprecations off when $VERBOSE is nil,
# RubyVM::InstructionSequence.compile_option(=).
p '"\u{3042}"'.undump rescue p $!
p '"\\u{3042}"'.undump rescue p $!
p '"\\u{1F600 3042}"'.undump rescue p $!
p '"\\u{}"'.undump rescue p $!
p '"\\u3042"'.undump rescue p $!
p '"\\xE3\\x81\\x82\\u{3042}"'.undump rescue p $!
p '"abc".force_encoding("ASCII-8BIT")'.undump rescue p $!
['"\\x3"', '"\\x3y"', '"\\u{110000}"', '"\\uD800"', '"\\u{D800}"', '"\\u{1234567}"', '"\\u{41"', '"\\u12"', '"\\xff\\u3042"', '"\\u3042\\x41"', '"\\u3042".force_encoding("ASCII-8BIT")', '"\\u{ 41  42 }"'].each { |s| p((s.undump rescue $!), (s.undump.encoding rescue nil)) }
p IO.popen([RbConfig.ruby, "-W0", "-W:deprecated", "-e", '$; = " "; $, = ""'], err: [:child, :out], &:read)
o = RubyVM::InstructionSequence.compile_option; p o[:inline_const_cache]
RubyVM::InstructionSequence.compile_option = { tailcall_optimization: true }; p RubyVM::InstructionSequence.compile_option[:tailcall_optimization]
RubyVM::InstructionSequence.compile_option = false; p RubyVM::InstructionSequence.compile_option.values_at(:inline_const_cache, :debug_level)
begin; RubyVM::InstructionSequence.compile_option = 1; rescue TypeError => e; p e; end
RubyVM::InstructionSequence.compile_option = o; p RubyVM::InstructionSequence.compile_option == o
