# Marshal.dump(obj, io) はバッファが BUFSIZ（8192）を超えたら途中で io.write し、その write が書き換えた文字列は「string modified during dump」（w_nbyte / w_bytes、test_marshal の test_modify_string_during_dump）（11/24）
str = "a" * 100
writer = Object.new
writer.define_singleton_method(:write) { |s| str.replace(""); s.bytesize }
r = begin
  (0..10_000).each { |i| str.replace("a" * 100); Marshal.dump(["x" * i, str], writer) }
  :no_raise
rescue RuntimeError => e
  [e.class, e.message]
end
p r
require "stringio"
io = StringIO.new; Marshal.dump(["x" * 20000, {a: "y" * 9000}, [1, 2.5]], io)
p Marshal.load(io.string) == ["x" * 20000, {a: "y" * 9000}, [1, 2.5]], io.string.bytesize
