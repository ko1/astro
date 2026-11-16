# Struct.new: a first argument that is not a Symbol is the class name (nil = anonymous), converted with to_str
def t(&b) = (p b.call rescue p [$!.class, $!.message.sub(/0x\h+/, "")])
t { Struct.new(1) }
t { Struct.new(1.5) }
t { Struct.new({}) }
t { Struct.new(Object.new) }
t { Struct.new(:a, 1) }
t { Struct.new("A", 1) }
t { Struct.new(nil, :a).members }
t { Struct.new(:a, keyword_init: true).keyword_init? }
t { Struct.new(keyword_init: true).members }
o = Object.new; def o.to_str = "Nm1117"
t { Struct.new(o, :x).name }
