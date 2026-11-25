# IO#read / readpartial / File.read の length が String の上限を超えても abort せず、バッファ付きは ArgumentError「string size too big」、それ以外は NoMemoryError（CRuby の割り当て失敗。アドレス空間を超える長さだけ: メモリ次第で通る 2**32 などは含めない。test_io の test_read_with_too_big_length、11/25）
def t(l) = (begin; r = yield; p [l, r.is_a?(String) ? [r.size, r.encoding] : r]; rescue Exception => e; p [l, e.class, e.message[0, 90]]; end)
mx = 2**63 - 1
IO.pipe do |r, w|
  w.write "foo\n" + "bar" * 100; w.close
  r.gets
  t(1) { r.read(mx - 1, String.new(encoding: Encoding::UTF_16LE)) }
end
IO.pipe { |r, w| w.write "abc" * 10; w.close; t(2) { r.read(mx) } }
IO.pipe { |r, w| w.write "abc" * 10; w.close; t(3) { r.read(mx - 1) } }
IO.pipe { |r, w| w.write "abc" * 10; w.close; t(4) { r.readpartial(mx) } }
IO.pipe { |r, w| w.write "abc" * 10; w.close; t(5) { r.readpartial(mx - 1) } }
IO.pipe { |r, w| w.write "abc" * 10; w.close; t(6) { r.read(10) } }
IO.pipe { |r, w| w.write "abc" * 10; w.close; t(7) { r.read(mx - 1, +"") } }
t(8) { File.read("/dev/null", mx) }
t(9) { File.binread("/dev/null", mx) }
t(10) { File.open("/dev/null") { |f| f.read(mx - 1) } }
t(11) { File.read("/dev/null", 2**64) }
t(12) { File.open("/dev/null") { |f| f.read(2**64) } }
