# Class/Module #dup and #clone run initialize_dup / initialize_clone / initialize_copy on the copy; String#unpack's
# block resizing the String or the format is "string modified"; class-variable reflection on a class's singleton
# answers for the class
b = Class.new
b.define_singleton_method(:initialize_dup) { |x| p [:dup, ancestors.size, x.equal?(A1020)]; super(x) }
A1020 = Class.new(b)
c = A1020.dup
p c.superclass.equal?(b)
a2 = Class.new
a2.define_singleton_method(:initialize_clone) { |x, **kw| p [:clone, ancestors.size, kw]; super(x, **kw) }
a2.clone
a2.clone(freeze: true)
k = Class.new; def k.initialize_copy(x) = (p [:kc, x.equal?(self)]; super)
k.dup
m = Module.new { def hi = :hi }; def m.initialize_copy(x) = (p [:mc]; super)
p Class.new { include m.dup }.new.hi
k2 = Class.new { @x = 1; class << self; attr_reader :x; end }
k2.define_singleton_method(:initialize_dup) { |o| p [:ivar, instance_variable_get(:@x)]; super(o) }
k2.dup

s = "ABCD"; r = []
begin; s.unpack("C*") { |x| r << x; s << "E" * 100 }; rescue => e; p e, r; end
s = "ABCD"; r = []
s.unpack("C*") { |x| r << x; s.upcase! }; p r
s = "C" * 40
p((s.unpack("L*") { s.clear } rescue $!))
fmt = "C" * 100
p((("A" * 40).unpack(fmt) { fmt.clear } rescue $!))
r = []; "AB".unpack("C*") { |x| r << x }; p r

module Ol1020; @@rule = 1; end
c = Class.new; c.extend(Ol1020)
p c.singleton_class.class_variables, (c.singleton_class.class_variable_get(:@@rule) rescue $!.class),
  c.singleton_class.class_variable_defined?(:@@rule)
c.class_variable_set(:@@foo, 1)
p c.singleton_class.class_variables, c.singleton_class.class_variable_get(:@@foo)
p Class.new(c).singleton_class.class_variables.sort
o = Object.new
p o.singleton_class.class_variables.size == Object.class_variables.size
