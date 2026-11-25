# eval / Binding#eval / instance_eval / class_eval(src, fname) の __FILE__ は fname の符号化を保つ（test_eval の test_file_encoding、11/24）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message]; end)
f = "\u{3042}.rb".encode("euc-jp")
u = "\u{3042}.rb"
e = lambda { |x| [x.encoding.name, x.bytes.size, x.valid_encoding?] }
t(1) { e.(eval("__FILE__", nil, f, 1)) }
t(2) { e.(eval("__FILE__", binding, f, 1)) }
t(3) { e.(binding.eval("__FILE__", f, 1)) }
t(4) { e.(Object.new.instance_eval("__FILE__", f, 1)) }
t(5) { e.(Object.class_eval("__FILE__", f, 1)) }
t(6) { e.(eval("__FILE__", nil, u, 1)) }
t(7) { e.(eval("eval('__FILE__', nil, f, 1)", binding)) }
t(8) { [eval("__FILE__", nil, f, 1) == f, eval("__FILE__", nil, f, 1).encoding.name] }
t(9) { e.(eval("__FILE__", nil, "\xA4\xA2".b, 1)) }
t(10) { e.(eval("__FILE__", nil, f.encode("utf-8"), 1)) }
t(11) { e.(eval("__FILE__", nil, "\u{3042}".encode("shift_jis"), 1)) }
t(12) { [e.(eval("__FILE__", nil, f, 1)), e.(eval("__FILE__", nil, u, 1))] }   # 直後の UTF-8 の名前に前の符号化が残らない
