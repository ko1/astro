# ENV's singleton class inspects as "#<Class:#<Object:0x…>>" (ENV is a plain Object in CRuby), not with ENV's contents
s = ENV.singleton_class
p s.inspect.sub(/0x\h+/, "X"), s.to_s.sub(/0x\h+/, "X"), s.name
def ENV.zz = 1
p ENV.singleton_class.inspect.sub(/0x\h+/, "X"), ENV.singleton_class.singleton_class.inspect.sub(/0x\h+/, "X")
p ENV.singleton_class.inspect.include?("=>")
