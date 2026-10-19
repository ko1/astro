# a module bound to a constant of itself (or of its own nested module) gets a temporary path, not a permanent name;
# set_temporary_name names the nested modules again
m = Module.new
m.const_set(:R, m)
p m.name.sub(/0x\h+/, "X")
m.set_temporary_name("tmp_m")
p m.name
m3 = Module.new
n = Module.new
m3.const_set(:N, n)
n.const_set(:Back, m3)
p m3.name.sub(/0x\h+/, "X")
m3.set_temporary_name("y")
p m3.name
Perm = m3
p m3.name, n.name

k = Module.new
k.const_set(:N, Module.new)
k::N.set_temporary_name(nil)
p k::N.name
k::N.const_set(:O, Module.new)
k.set_temporary_name("fake")
p k::N.name, k::N::O.name
k.set_temporary_name(nil)
p k::N.name, k::N::O.name
