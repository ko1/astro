# Enumerator#inspect の keyword の値は #to_s で出る（位置引数は inspect）: `offset: x`・`e: `（監査 11/25）
p [1, 2].to_enum(:foo, offset: "x")
p [1, 2].to_enum(:foo, 3, a: "x", b: :y, c: 1.5, d: [1], e: nil)
p [1, 2].to_enum(:foo, "s", :sym, nil)
p [1, 2].find_index(offset: "x")
p [1, 2].find_index(offset: 3)
p [1, 2].rindex(offset: -1)
p [1, 2].each_slice(2)
p "x".to_enum(:each_line, chomp: true)
# ブロックなしの each_line / foreach の Enumerator は呼び出しの引数をそのまま名前に出す
require "stringio"
s = "a\nb\n"
p s.each_line(chomp: true), s.each_line("b", chomp: true), s.each_line, s.each_char
p s.each_line(chomp: true).to_a, s.each_line("b", chomp: true).to_a
x = ->(o) { o.inspect.sub(/0x\h+/, "XX") }
p x.(StringIO.new(s).each_line(chomp: true)), x.(StringIO.new(s).each_line), x.(StringIO.new(s).each_line("b")), x.(StringIO.new(s).each_line("b", 3, chomp: true))
p StringIO.new(s).each_line(chomp: true).to_a
p File.foreach("/dev/null"), File.foreach("/dev/null", chomp: true), File.foreach("/dev/null", "x", 5), IO.foreach("/dev/null")
p File.foreach("/dev/null", chomp: true).to_a, File.foreach("/dev/null").size
