# Object#clone copies the singleton class's own singleton class; Class#clone does not.
klass = Class.new { def self.bar = :bar }
o = klass.new
o.singleton_class.singleton_class.define_method(:s2_method) { :s2 }
cl = o.clone
p o.singleton_class.instance_methods(false), cl.singleton_class.instance_methods(false)
p o.singleton_class.s2_method, cl.singleton_class.s2_method
p o.singleton_class.singleton_class.instance_methods(false), cl.singleton_class.singleton_class.instance_methods(false)
cl.singleton_class.singleton_class.define_method(:s3) { 1 }
p o.singleton_class.singleton_class.instance_methods(false).sort
q = Object.new; def q.a = 1
q2 = q.clone; p q2.a, q2.singleton_class.singleton_class.instance_methods(false)
C = Class.new { class << self; class << self; def mm = :mm; end; end }
D = C.clone
p D.singleton_class.mm rescue p $!
