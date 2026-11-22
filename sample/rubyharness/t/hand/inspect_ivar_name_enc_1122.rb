# Kernel#inspect with a non-UTF-8 ivar name: the result takes the name's encoding by negotiated appends (CRuby), or CompatibilityError
def t = (yield rescue [$!.class, $!.message])
nm = "@\xA4\xA2".force_encoding("EUC-JP")
o = Object.new
o.instance_variable_set(nm, 1)
s = o.inspect
p s.encoding, s.valid_encoding?, s.bytes.last(6)
o2 = Object.new
o2.instance_variable_set(nm, "x".encode("EUC-JP"))
p t { o2.inspect.encoding }
o3 = Object.new
o3.instance_variable_set(nm, "あ")
p t { o3.inspect.encoding }
o4 = Object.new
o4.instance_variable_set(:@a, 1); o4.instance_variable_set(nm, 2)
p t { o4.inspect.encoding }
nm = "@\xA4\xA2".force_encoding("EUC-JP")
o = Object.new; o.instance_variable_set(nm, o)
p t { o.inspect.sub(/0x\h+/, "X").sub(/0x\h+/, "X").force_encoding("BINARY") }
x = Object.new; x.instance_variable_set(nm, [1, :a, nil]); x.instance_variable_set(:@b, "s".encode("EUC-JP"))
p t { x.inspect.sub(/0x\h+/, "X").force_encoding("BINARY") }
y = Object.new; def y.instance_variables_to_inspect = [] ; y.instance_variable_set(nm, 1)
p t { y.inspect.sub(/0x\h+/, "X") }
e = "@\xA4\xA2".force_encoding("EUC-JP"); u = "@い"; s = "@\x82\xA0".force_encoding("Shift_JIS")
[[e, u], [u, e], [e, s], [e, :@a], [u, s]].each do |a, b|
  o = Object.new; o.instance_variable_set(a, 1); o.instance_variable_set(b, 2)
  p t { r = o.inspect; [r.encoding, r.valid_encoding?, r.sub(/0x\h+/, "X")] }
end
o = Object.new; o.instance_variable_set(e, "é"); p t { o.inspect.encoding }
o = Object.new; o.instance_variable_set(u, "\xA4\xA2".force_encoding("EUC-JP")); p t { o.inspect.encoding }
