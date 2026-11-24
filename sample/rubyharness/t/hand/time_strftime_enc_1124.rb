# Time#strftime の結果は書式の encoding、%Z のゾーン名が ASCII でなく encoding が違えば: 書式が ASCII だけならゾーン名の encoding、そうでなければゾーン名を書式の encoding に変換（test_time_tz の test_strftime_zone_abbreviation、11/24）
class TZ
  attr_reader :name
  def initialize(name, abbr, off) = (@name, @abbr, @off = name, abbr, off)
  def abbr(t) = @abbr
  def utc_to_local(t) = t + @off
  def local_to_utc(t) = t - @off
end
zone = TZ.new("Encoding", "éAAA", 0)
enc = Encoding::ISO_8859_1
[["A%Z"], ["\u0080%Z"]].each do |(f)|
  out = Time.new(2020, 1, 1, 0, 0, 0, zone).strftime(f.encode(enc))
  p out, out.encoding, out.valid_encoding?
end
zone = TZ.new("Encoding", "\u{6771 4eac}".encode(Encoding::SJIS), 0)
out = Time.new(2020, 1, 1, 0, 0, 0, zone).strftime("%Z"); p out, out.encoding
out = Time.new(2020, 1, 1, 0, 0, 0, zone).strftime("x%Z".encode(Encoding::EUC_JP)); p out, out.encoding
t = Time.utc(2020, 1, 2, 3, 4, 5); p t.strftime("%Y".encode("ISO-8859-1")).encoding, t.strftime("%Y".encode("US-ASCII")).encoding, t.strftime("%Y").encoding, t.strftime("é%Y".encode("ISO-8859-1")).encoding, t.strftime("%Y".encode("EUC-JP")).encoding, t.strftime("%Z").encoding, t.strftime("%Z".encode("ISO-8859-1")).encoding
