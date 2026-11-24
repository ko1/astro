# 無名の module の中の module（#<Module:0x…>::N）: トップレベルの定数に入れると正式な名前（X）、set_temporary_name(nil) で消えた内側の名前は外側が定数になると戻る（Y::N）、Marshal.dump は # で始まる名前を無名として TypeError（class2path）、singleton class 自体は「singleton class can't be dumped」（11/24）
m = Module.new
m.const_set(:N, Module.new)
X = m::N
p X.name
m2 = Module.new
m2::N = Module.new
m2.set_temporary_name nil
Y = m2
p m2::N.name
m3 = Module.new; m3::N = Module.new; m3.set_temporary_name "t"; p m3::N.name; m3.set_temporary_name nil; p m3::N.name
c = Class.new; c::K = Class.new
p((Marshal.dump(c::K) rescue [$!.class, $!.message.sub(/0x\h+/, "X")]))
p((Marshal.dump(c::K.new) rescue [$!.class, $!.message.sub(/0x\h+/, "X")]))
p((Marshal.dump(Object.new.singleton_class) rescue [$!.class, $!.message]))
o = Object.new; def o.x = 1
p((Marshal.dump(o) rescue [$!.class, $!.message]))
