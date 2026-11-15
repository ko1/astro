# The head of a constant path (`module Chain::Foo`, `Chain::X = 1`) is looked up through
# a module included at the top level, like a bare constant is.
module RF
  module Chain
  end
  class Lazy
  end
end
include RF
p Chain
module Chain::Foo
  p Module.nesting
end
class Chain::Bar
  p Module.nesting
end
class Lazy::Baz
  p Module.nesting
end
Chain::Qux = 1
p Chain.constants.sort
p Lazy.constants.sort
def Chain.hello = :hello
p Chain.hello
p defined?(Chain::Foo)

# the path may lead back to the same module, and a constant of that name inside it wins from then on
Chain::Itself = Chain
p Chain::Itself.equal?(Chain)
module Chain::Itself
  module Nxt
  end
  p Module.nesting
end
p Chain::Nxt
module Chain::Chain
  p Module.nesting
  p Chain
  Current = Chain::Nxt
end
p Chain::Chain::Current
include Chain
p Chain
p Object.ancestors.first(4)
