# `class C < nil` is a TypeError (the superclass was written), and the messages name the class of the value
[nil, false, true, 1, "s", :s, Object.new, Kernel, Class.new.singleton_class, Class.new.new].each do |v|
  a = (Class.new(v) rescue $!.message.sub(/0x\h+/, "X"))
  b = (eval("class CC < v; end") rescue $!.message.sub(/0x\h+/, "X"))
  p [a, b]
end
