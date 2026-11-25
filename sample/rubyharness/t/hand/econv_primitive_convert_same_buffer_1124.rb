# Converter#primitive_convert(s, s) は ArgumentError「cannot convert into the source string」、別の String なら追記（test_econv の test_primitive_convert_same_buffer、11/24）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message]; end)
ec = Encoding::Converter.new("UTF-8", "ISO-8859-1")
s = +"abc"
t(1) { ec.primitive_convert(s, s) }
t(2) { ec.primitive_convert(s, s, 0, 64) }
obj = Object.new
obj.define_singleton_method(:to_str) { s }
t(3) { ec.primitive_convert(obj, s) }
t(4) { ec.primitive_convert(s, obj) }
src = +"abc" * 50
dst = src.dup
t(5) { [ec.primitive_convert(src, dst), src, dst == "abc" * 100] }
t(6) { ec.primitive_convert(nil, +"") }
