# a class body in an unnamed module's eval reads ITS module's constants, not the first such P's (racc chk.y: two parsers)
m1 = Module.new { instance_eval("X = 1; class P; Y = X; end") }
m2 = Module.new { instance_eval("X = 2; class P; Y = X; end") }
p m1.singleton_class::P::Y, m2.singleton_class::P::Y
m3 = Module.new { class_eval("X = 3; class P; Y = X; end") }
m4 = Module.new { class_eval("X = 4; class P; Y = X; end") }
p m3::P::Y, m4::P::Y
SRC = "class Number; end\nclass P; def self.n = Number; end\n"
m1 = Module.new { instance_eval(SRC) }
p Object.const_defined?(:Number, false), m1.singleton_class.const_defined?(:Number, false)
m2 = Module.new { instance_eval(SRC) }
n1 = m1.singleton_class.const_get(:Number); n2 = m2.singleton_class.const_get(:Number)
p m2.singleton_class.const_get(:P).n.equal?(n2), m2.singleton_class.const_get(:P).n.equal?(n1)
