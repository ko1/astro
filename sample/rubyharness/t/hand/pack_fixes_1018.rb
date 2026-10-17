# pack/unpack: u line cap 63, unpack with a block, P buffer length, ASCII-incompatible template, M invalid escapes, length overflow RangeError, b/B count padding, x! alignment from offset: (2026-10-18)
def t = (yield rescue $!)
p ["a"*80].pack("u68"), ["abcdefghi"].pack("u6")
r = :ok; p("".unpack("i") { |x| r = x }, r)
ret = []; "ABCD".unpack("CCCC") { |v| ret << v }; p ret
p t { ["abc"].pack("P4") }, t { [""].pack("P") }
p t { ["foo"].pack("u".encode("UTF-32BE")) }
p "=0Z=\n".unpack("M"), "=\r\n".unpack("M")
p t { "0123456789".unpack("@#{2**64 - 100}C10") }, t { [].pack("C100000000000000000000") }
p ["1"].pack("b2"), ["1"].pack("b3"), ["1"].pack("B2")
p "\x01\x00\x00\x00\x02".b.unpack("C x!4 C"), [1, 2].pack("C x!4 C")
buffer = +"z"; [1, 2].pack("C x!4 C", buffer: buffer); p buffer, buffer.unpack("C x!4 C", offset: 1)
b = +"\x01"; p [2].pack("q", buffer: b) rescue p $!
p "=0Z=\n".unpack("M"), "=\r\n".unpack("M"), "a=".unpack("M"), "=41=42".unpack("M"), "x=4".unpack("M"), "=4\nb".unpack("M"), "ab=\r\ncd".unpack("M")
r2 = []; "\x01\x02".unpack("C3") { |v| r2 << v }; p r2
p "z\x01\x00\x00\x02".unpack("C @!4 C", offset: 1)
