# `# shareable_constant_value:` magic comment: experimental_everything / experimental_copy make the assigned value
# shareable; literal freezes the literal parts and requires the rest to be shareable already (Ractor::IsolationError).
def t(name)
  r = yield
  puts "#{name}: #{r.inspect}"
rescue => e
  puts "#{name}: #{e.class}: #{e.message}"
end

t(:everything) { eval(<<~'RUBY') }
  # shareable_constant_value: experimental_everything
  A1 = [[1]]
  # shareable_constant_value: none
  B1 = [[2]]
  [Ractor.shareable?(A1), Ractor.shareable?(A1[0]), Ractor.shareable?(B1)]
RUBY

t(:literal) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  C2 = [["shareable", "constant#{nil}"]]
  foo = 1
  bar = 2
  H2 = { foo => bar }
  K2 = { 'Object' => Object, 'String' => String }
  [Ractor.shareable?(C2), H2, Ractor.shareable?(H2), Ractor.shareable?(K2)]
RUBY

t(:copy) { eval(<<~'RUBY') }
  # shareable_constant_value: experimental_copy
  obj = [["unshareable"]]
  A3 = obj
  [Ractor.shareable?(A3), Ractor.shareable?(obj), A3 == obj, A3.equal?(obj)]
RUBY

t(:unshareable_literal) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  C4 = ["Not " + "shareable"]
RUBY

t(:path) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  B5 = Class.new
  B5::C = ["Not " + "shareable"]
RUBY

t(:top_or) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  ::C6 ||= ["Not " + "shareable"]
RUBY

t(:dynamic) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  B7 = Class.new
  def self.expr7 = B7
  expr7::C ||= ["Not " + "shareable"]
RUBY

t(:nonliteral) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  var = [:not_frozen]
  C8 = var
RUBY

t(:begin) { eval(<<~'RUBY') }
  # shareable_constant_value: literal
  D9 = begin [] end
RUBY

t(:unfrozen) { eval(<<~'RUBY') }
  # shareable_constant_value: experimental_everything
  o = Object.new
  def o.freeze = self
  C10 = [o]
RUBY

t(:nested) { eval(<<~'RUBY') }
  # shareable_constant_value: none
  class X11
    # shareable_constant_value: experimental_everything
    var = [[1]]
    A = var
  end
  B11 = []
  [Ractor.shareable?(X11::A), Ractor.shareable?(B11)]
RUBY

t(:kwsplat) { eval(<<~'RUBY') }
  # shareable_constant_value: experimental_everything
  x = { x: {} }
  A12 = { **x }
  [A12, Ractor.shareable?(A12)]
RUBY
