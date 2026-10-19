# bare `super` inside eval / binding.eval of a method: forwards the method's arguments
a = Class.new { def foo(x = 1) = "A#{x}"; def bar = "B" }
b = Class.new(a) do
  def foo(x = 2) = binding.eval("super")
  def bar = binding.eval("super")
end
c = Class.new(a) do
  def foo(x = 2) = eval("super")
  def bar = eval("super")
end
d = Class.new(a) do
  def bar
    [1].map { binding.eval("super") }
  end
end
p b.new.foo, b.new.foo(7), b.new.bar, c.new.foo(3), c.new.bar, d.new.bar
