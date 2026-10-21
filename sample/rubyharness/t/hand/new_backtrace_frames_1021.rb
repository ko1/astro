# Class#new: the frames a builtin #initialize shows (CRuby: "Range#initialize",
# "String.new" for the classes with a `new` of their own) and the call line.
class Foo; def initialize(a) = raise("x"); end
class Bar < String; end
def t
  yield
rescue => e
  p e.class, e.backtrace[0..1].map { |s| s.sub(/^.*\//, "") }
end
t { [1].first(-1) }
t { String.new(1) }
t { Bar.new(1) }
t { Array.new(-1) }
t { Range.new(1, "a") }
t { x = Object.new; (0..x) }
t { Struct.new(1) }
t { Foo.new(1) }
t { String.send(:new, 1) }
