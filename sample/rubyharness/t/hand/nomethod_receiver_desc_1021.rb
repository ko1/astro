# NoMethodError's receiver text for builtin kinds and operators, the classes without .new, and error_highlight
# on a line of nested blocks.
def t
  yield
rescue NameError => e
  puts e.detailed_message(highlight: false).gsub(/0x\h+/, "XX")
end
t { 1.time {} }
t { proc {}.baz }
t { [1].map { _1.bar } }
t { method(:p).baz }
t { method(:p).unbind.baz }
t { Thread::Mutex.new.zz }
class Q; end
t { Q + 1 }
t { Comparable + 1 }
t { binding.local_variable_get(:foo) }
[Binding, Method, UnboundMethod, Encoding, Thread::Backtrace::Location].each do |k|
  t { k.new }
end
p Encoding.singleton_methods.include?(:__new), caller_locations(0)[0].lineno
