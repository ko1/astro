%i[include public private define_method using ruby2_keywords].each { |m| p [m, method(m).arity, method(m).owner == singleton_class] }
p Module.instance_method(:using).arity
p((define_method rescue $!.message))
p((define_method(:a, :b, :c) rescue $!.message))
p define_method(:zz1) { 1 }, zz1
p((using rescue $!.message))
