# super in a proc that outlived its define_method'd body; Method#to_proc.binding's cref;
# malformed name Strings raise EncodingError; a const written in a block inside `class << obj`
c1 = Class.new { def m(x = 0) = [:m1, x] }
c2 = Class.new(c1) { define_method(:m) { |x = 1| Proc.new { super(x + 1) } } }
p c2.new.m.call
c3 = Class.new(c1) { define_method(:m) { [1].map { super() } } }
p c3.new.m
o = Object.new
def o.helper = :h
pr = Class.new(c1) { define_method(:m) { -> { super(9) } } }.new.m
p o.instance_exec(&-> { :no_dm })
p pr.call

class C; D = "Const_D"; def foo; a = 1; end; end
b = C.new.method(:foo).to_proc.binding
p b.local_variables, b.eval("D"), b.eval("Module.nesting")

def t(label)
  p [label, yield]
rescue Exception => e
  p [label, e.class, e.message]
end
t(:const_defined) { Math.const_defined?("\xC3") }
t(:const_get) { Math.const_get("\xC3") }
t(:ivar_get) { Object.new.instance_variable_get("@\xC3") }
t(:ivar_defined) { Object.new.instance_variable_defined?("@\xC3") }
t(:binary_ok) { Math.const_defined?("\xC3".b) }

$i = 0
objs = []
2.times {
  objs << obj = Object.new
  class << obj
    1.times { CONST = ($i += 1) }
    def foo = [nil].map { CONST }
  end
}
p objs.map(&:foo)
p Object.const_defined?(:CONST)
