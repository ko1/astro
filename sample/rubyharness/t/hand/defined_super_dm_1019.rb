# defined?(super) in a block that became a define_method body; defined?(fcall) asks respond_to_missing?
class P; def f = :pf; end
pr = proc { defined?(super) }
p pr.call
class Q2 < P; end
Q2.send(:define_method, :f, &pr)
p Q2.new.f
class Q3; end
Q3.send(:define_method, :f, &pr)
p Q3.new.f
p [1].map { defined?(super) }
def m = [1].map { defined?(super) }
p m
class P; def g = [1].map { defined?(super) }; end
class Q2; def g = [1].map { defined?(super) }; end
p Q2.new.g
a = Class.new { def self.def_f! = singleton_class.send(:define_method, :f) { defined? super } }
aa = Class.new(a)
a.def_f!
p a.f, aa.f
aa.def_f!
p aa.f, a.f
class RM
  attr_reader :called
  def respond_to_missing?(m, p = false) = (@called = true; false)
  def existing_func = 1
  def func_defined_existing_func = defined?(existing_func)
  def func_defined_non_existing_func = defined?(non_existing_func)
end
o = RM.new
p o.func_defined_existing_func, o.called, o.func_defined_non_existing_func, o.called
x = Object.new
x.instance_variable_set("@\u{3046}".encode(Encoding::EUC_JP), 6)
p x.inspect.include?("=6")
