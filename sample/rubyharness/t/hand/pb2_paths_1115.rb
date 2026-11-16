# pb2 (2026-11-15): force_encoding(Encoding), ascii_only?, pack / unpack1 の float 1 個の近道、buf << byte、
# 生存率の高い確保（世代別 GC の昇格年齢の調整）

# --- String#force_encoding(Encoding) ---
[Encoding::UTF_8, Encoding::BINARY, Encoding::ASCII_8BIT, Encoding::US_ASCII, Encoding::ISO_8859_1, Encoding::EUC_JP,
 Encoding::UTF_16LE, "UTF-8", "binary", "us-ascii", "utf-8", :sym, nil, 1].each do |e|
  s = "ab\xE3\x81\x82".b
  r = begin
    x = s.force_encoding(e)
    [x.equal?(s), s.encoding, s.valid_encoding?, s.bytes, s.size]
  rescue => ex
    [ex.class, ex.message]
  end
  p [e, r]
end
class ToStrEnc; def to_str = "US-ASCII"; end
p "abc".dup.force_encoding(ToStrEnc.new).encoding
p((begin; "abc".freeze.force_encoding(Encoding::UTF_8); rescue => ex; [ex.class, ex.message]; end))
s = "x".b; 3.times { s = s.force_encoding(Encoding::UTF_8).force_encoding(Encoding::BINARY) }; p s.encoding
class SubStr < String; end
p SubStr.new("q").force_encoding(Encoding::BINARY).class

# --- String#ascii_only? ---
(0..20).each do |n|
  base = "a" * n
  r = [base.ascii_only?, base.b.ascii_only?]
  n.times do |i|
    t = base.b; t.setbyte(i, 0x80 + i); r << t.ascii_only?
    u = base.dup; u[i] = "é"; r << u.ascii_only?
  end
  p [n, r]
end
p "abc".encode("UTF-16LE").ascii_only?, "".ascii_only?, "\x7f".ascii_only?, "\x80".b.ascii_only?

# --- Array#pack(float, buffer:) / String#unpack1(float, offset:) ---
%w[E e G g D d F f].each do |d|
  buf = "ab".b
  r = [1.5].pack(d, buffer: buf)
  p [d, r.equal?(buf), buf.bytes, buf.encoding, r.unpack1(d, offset: 2), buf.unpack1(d, offset: 0).class]
  p [d, [3].pack(d, buffer: "".b).bytes, [1.5, 2.5].pack(d, buffer: "".b).bytes, [1.5, 2.5].pack(d + "2", buffer: "".b).bytes]
  p [d, [-0.0].pack(d, buffer: "".b).bytes, [Float::NAN].pack(d).unpack1(d).nan?, [Float::INFINITY].pack(d, buffer: "".b).unpack1(d, offset: 0)]
end
u8 = +"é"
p [[1.5].pack("E", buffer: u8).bytes, u8.encoding]
p((begin; [1.5].pack("E", buffer: "x".freeze); rescue => ex; [ex.class]; end))
p((begin; [1.5].pack("E", buffer: 1); rescue => ex; [ex.class, ex.message]; end))
p((begin; [1.5].pack("E", bufer: "".b); rescue => ex; [ex.class, ex.message]; end))
p((begin; [nil].pack("E", buffer: "".b); rescue => ex; [ex.class, ex.message]; end))
p((begin; [].pack("E", buffer: "".b); rescue => ex; [ex.class, ex.message]; end))
bin = [1.25, -2.5, 1e300].pack("E3").b
[0, 8, 16, 17, 23, 24, -8, -24, -25, 100].each do |off|
  r = begin; bin.unpack1("E", offset: off); rescue => ex; [ex.class, ex.message]; end
  p [off, r]
end
p bin.unpack1("e", offset: 20), bin.unpack1("e", offset: 21), bin.unpack1("G", offset: 16), bin.unpack1("g", offset: 1)
p bin.unpack1("E"), bin.unpack1("C", offset: 3), bin.unpack1("E2", offset: 8), bin.unpack1(" E", offset: 8)
big = ([1.5] * 3).pack("E*"); acc = 0.0; i = 0
while i < 24; acc += big.unpack1("E", offset: i); i += 8; end
p acc

# --- String#<< Integer ---
b = "".b; 300.times { |i| b << (i & 0xff) }; p b.bytesize, b.encoding, b.sum, b.getbyte(255), b.getbyte(299)
u = +""; 200.times { |i| u << (i + 30) }; p u.size, u.bytesize, u.encoding, u.valid_encoding?
a = "".force_encoding("US-ASCII"); (a << 65 << 0x7f); p a, a.encoding
p((begin; "".b << 256; rescue => ex; [ex.class, ex.message]; end))
p((begin; "".b << -1; rescue => ex; [ex.class, ex.message]; end))
p((begin; "x".freeze << 65; rescue => ex; [ex.class]; end))
p((begin; "".force_encoding("US-ASCII") << 200; rescue => ex; [ex.class, ex.message]; end))
x = [1, 2]; x << 3; p x, 1 << 70, (1 << 3), 5 << -1
sb = SubStr.new("s"); sb << 66; p sb, sb.class

# --- 生き残る確保が多い形（splay）: 古い木へ新しい子を挿し替え続ける。GC STRESS のときは量を減らす（出力は量によらない） ---
class PNode
  attr_accessor :l, :r, :v
  def initialize(v, l, r) = (@v = v; @l = l; @r = r)
end
def mk(d, tag) = d == 0 ? { a: [0, 1, 2, tag], s: "leaf #{tag}" } : PNode.new(tag, mk(d - 1, tag), mk(d - 1, tag))
def sum(n) = n.is_a?(Hash) ? n[:a].sum + n[:s].size : n.v + sum(n.l) + sum(n.r)
def expect(d, tag) = d == 0 ? 3 + tag + 5 + tag.to_s.size : tag + 2 * expect(d - 1, tag)
scale = (ENV.key?("BARUBY_GC_STRESS") || ENV.key?("ASTRO_GC_STRESS")) ? 1 : 40
ns = 8 * scale
slots = Array.new(ns) { |i| mk(4, i) }
want = Array.new(ns) { |i| expect(4, i) }
ok = true
(50 * scale).times do |i|
  j = (i * 7919) % ns
  ok &&= sum(slots[j]) == want[j]
  slots[j] = mk(4, i); want[j] = expect(4, i)
  if i % 3 == 0   # an old node takes a young child
    k = (j + 1) % ns
    want[k] += sum(slots[j].r) - sum(slots[k].l)
    slots[k].l = slots[j].r
  end
end
p ok, slots.each_with_index.all? { |n, i| sum(n) == want[i] }
keep = []; base = 0
(6000 * scale).times { |i| keep << [i, "k#{i}"]; (keep.shift; base += 1) if keep.size > 1500 * scale }
p keep.each_with_index.all? { |(n, s), i| n == base + i && s == "k#{base + i}" }
GC.start
p slots.each_with_index.all? { |n, i| sum(n) == want[i] }, keep.each_with_index.all? { |(n, s), i| n == base + i && s == "k#{base + i}" }

# --- 式展開: US-ASCII の片（数の to_s）を UTF-8 / BINARY の文字列へ ---
f = 0.7391482; n = 12345; us = "ab".force_encoding("US-ASCII"); bad = "\xff".force_encoding("US-ASCII"); bin = "\xfe".b
u8 = "é"
[f, n, us, bad, bin, u8, :sym, nil, f.to_s, n.to_s].each do |x|
  r = begin
    a = "String for key #{x} in leaf node"; b = "é#{x}é#{x}"; c2 = "#{x}"; d = "#{x}é"; e = "x#{x}"
    [a, b, c2, d, e].map { |s| [s, s.encoding, s.valid_encoding?, s.bytesize] }
  rescue => ex
    [ex.class, ex.message]
  end
  p r
end
bb = "\xfe".b
p((begin; s = "#{bb}#{n}#{f}"; [s, s.encoding]; rescue => ex; [ex.class, ex.message]; end))
p((begin; s = "#{bb}é#{n}"; [s, s.encoding]; rescue => ex; [ex.class, ex.message]; end))
p((begin; s = "#{us}#{n}#{u8}"; [s, s.encoding]; rescue => ex; [ex.class, ex.message]; end))
p((begin; s = "#{bad}#{n}"; [s, s.encoding, s.valid_encoding?]; rescue => ex; [ex.class, ex.message]; end))
p((begin; s = "é#{bad}"; [s, s.encoding, s.valid_encoding?]; rescue => ex; [ex.class, ex.message]; end))
# --- nil / true / false / Symbol と他の値の == ---
vals = [nil, true, false, :a, :b, 0, 1, 1.0, "a", [], {}, Object.new.class, 2**70]
r = []
[nil, true, false, :a].each { |l| vals.each { |v| r << (l == v) << (v == l) << (l != v) } }
p r.each_slice(13 * 3).map { |row| row.map { |b| b ? 1 : 0 }.join }
class Symbol; alias_method :__oeq, :==; def ==(o) = o == 42 ? true : __oeq(o); end
p :a == 42, :a == :a, :a == :b, nil == 42
class Symbol; alias_method :==, :__oeq; end
class NilClass; def ==(o) = o == 7; end
p nil == 7, nil == nil, nil == false
class NilClass; def ==(o) = equal?(o); end
p nil == 7, nil == nil
# --- pack / unpack1: キーワードの渡し方いろいろ（リテラル・**h・send・Method・再定義） ---
p((begin; "a".unpack1; rescue => ex; [ex.class, ex.message]; end))
p((begin; [1].pack; rescue => ex; [ex.class, ex.message]; end))
p((begin; [1].pack("C", bufer: "".b); rescue => ex; [ex.class, ex.message]; end))
p [65, 66].pack("C*"), [65].pack("C", buffer: nil), "AB".unpack1("C"), "AB".unpack1("C", offset: 1), "AB".unpack1("a*", offset: 1)
p [1, 2].send(:pack, "C*", buffer: +"x"), "xyz".public_send(:unpack1, "a", offset: 2), [1].method(:pack).call("C"), "q".method(:unpack1).unbind.bind("z").call("a")
h = { buffer: +"zz" }; p [7].pack("C", **h), h
o = { offset: 1 }; p "abc".unpack1("a", **o)
class Array; alias_method :pk2, :pack; end; class String; alias_method :up2, :unpack1; end
p [1.5].pk2("E", buffer: "".b).bytes, [1.5].pack("E").up2("E", offset: 0)
def kwsite(a, s, b, o) = [a.pack("E", buffer: b), s.unpack1("E", offset: o)]
3.times { |i| p kwsite([i + 0.5], [i + 0.25].pack("E"), "".b, 0) }
p((begin; kwsite([1.5], "x", "".b, 9); rescue => ex; [ex.class, ex.message]; end))
p((begin; kwsite([1.5], [2.5].pack("E"), "x".freeze, 0); rescue => ex; [ex.class]; end))
p kwsite([1, 2], "abcdefgh", +"zz", 0), kwsite([3.5], "abcdefghi", "".b, 1)
class SubAry < Array; def pack(fmt, buffer: nil) = "sub:#{fmt}:#{buffer.inspect}"; end
class SubS2 < String; def unpack1(fmt, offset: 0) = "subs:#{fmt}:#{offset}"; end
p kwsite(SubAry.new([1.5]), SubS2.new("x"), "b", 3), kwsite([1.5], [9.5].pack("E"), "".b, 0)
class Array; alias_method :__opack, :pack; def pack(*a, **k) = "mine:" + __opack(*a, **k); end
p [65].pack("C"); class Array; alias_method :pack, :__opack; end; p [65].pack("C")
# --- Float#to_s: 15 桁で戻らない値（16 / 17 桁）と短い値、範囲の外（指数表記） ---
rng = Random.new(42)
fl = Array.new(3000) { rng.rand }
p fl.first(8).map(&:to_s), fl.map(&:to_s).join.sum, fl.map { |x| x.to_s.size }.tally.sort
scales = [1e-320, 1e-300, 1e-20, 1e-7, 1e-5, 1e-4, 1.0, 123.0, 1e14, 1e15, 1e16, 1e17, 1e22, 1e100, 1e300, -1e-9, -3e18]
p scales.map { |sc| fl.first(40).map { |x| (x * sc).to_s }.join(",").sum }
p scales.map { |sc| (fl[0] * sc).to_s }, scales.map(&:to_s)
p [0.1, 0.5, 1.0 / 3, 2.0 / 3, 1e15 + 0.3, 123456789012345.6, 1234567890123456.7, 9007199254740993.0, 5e-324, 1.7976931348623157e308, 4.35, 0.1 + 0.2, 1e23, 9.999999999999999e22].map(&:to_s)
p fl.first(200).all? { |x| x.to_s.to_f == x && "#{x}" == x.to_s }
