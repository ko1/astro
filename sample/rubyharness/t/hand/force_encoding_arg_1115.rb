# String#force_encoding with an Encoding, a name, a #to_str object, and wrong arguments
s = +"abc\xE3\x81\x82"
[Encoding::UTF_8, Encoding::BINARY, Encoding::ASCII_8BIT, Encoding::US_ASCII, Encoding::UTF_16LE, Encoding::EUC_JP, Encoding::Shift_JIS,
 Encoding::ISO_8859_1, Encoding::Windows_31J, Encoding.default_external, "utf-8", "BINARY", "ascii", "CP932", :none].each do |e|
  r = begin; s.force_encoding(e); rescue => x; x.class; end
  p [e.to_s, r.equal?(s), s.encoding, s.valid_encoding?, s.bytesize, (s.length rescue :err)]
end
o = Object.new
def o.to_str = "UTF-16BE"
p s.force_encoding(o).encoding
class EncLike
  def initialize(n) = @name = n
  def name = @name
end
class EncStr < EncLike
  def to_str = @name
end
p s.force_encoding(EncStr.new("EUC-JP")).encoding
p((s.force_encoding(nil) rescue $!.class), (s.force_encoding(1) rescue $!.class), (s.force_encoding("no-such") rescue $!.class), (s.force_encoding rescue $!.class))
p(("lit".freeze.force_encoding(Encoding::BINARY) rescue $!.class), (:sym.to_s.dup.force_encoding(Encoding::BINARY).encoding))
x = +"héllo"
5.times { x.force_encoding(Encoding::BINARY); x.force_encoding(Encoding::UTF_8) }
p x, x.encoding, x.length, x.b.force_encoding(::Encoding::UTF_8) == x, x.dup.force_encoding(Encoding.find("binary")).length
