# attr_* names keep the name's encoding: the ivar and the writer are the same symbols as `@r\xE9` written in that encoding.
iso = Encoding::ISO_8859_1
c = Class.new do
  attr_accessor "r\xe9sum\xe9".force_encoding(iso), :ab
  eval("def initialize(x) @r\xe9sum\xe9 = x; end".force_encoding(iso))
end
o = c.new(10)
w = c.instance_methods(false).grep(/=\z/).find { _1.encoding == iso }
p w, w.encoding
o.__send__(w, o)
p o.instance_variables, o.instance_variables.map(&:encoding)
l = Marshal.load(Marshal.dump(o))
p l.instance_variables.size, l.instance_variable_get(o.instance_variables[0]).equal?(l)
o.ab = 1; p o.instance_variables.last, o.instance_variables.last.encoding
