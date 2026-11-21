def try = (yield rescue $!.class)
class RT; def respond_to?(m) = true; end
x = RT.new
p try { [1].concat(x) }
p try { Array(x).map(&:class) }
class RT2; def respond_to?(m, priv = false) = m == :to_ary; def to_ary = [9]; end
p [1].concat(RT2.new), Array(RT2.new)
class RT3; def respond_to?(*) = false; def to_ary = [8]; end
p try { [1].concat(RT3.new) }
p Array(RT3.new).size
class RT4; def respond_to?(a, b, c) = true; end
p try { [1].concat(RT4.new) }
p try { Integer(RT.new) }
