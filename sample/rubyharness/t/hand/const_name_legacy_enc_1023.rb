# A constant name in a legacy encoding (ISO-8859-15 Þ, Windows-31J / EUC-JP fullwidth Ａ, Α) is judged by its own
# character, and the bytes after the head by characters (a Windows-31J trail byte can be `), as CRuby does.
[*%W"\u{00de} \u{00C0}".flat_map {|c| [c, c.encode("iso-8859-15")]}, "\u{1c4}", "\u{1f2}", "\u{1f88}", "\u{370}",
 *%W"\u{391} \u{ff21}".flat_map {|c| [c, c.encode("cp932"), c.encode("euc-jp")]}].each do |n|
  m = Module.new
  r = []
  r << (m.const_defined?(n) rescue $!.class)
  r << (m.const_get(n) rescue $!.class)
  r << (eval("defined?(m::#{n})") rescue $!.class)
  r << (m.const_set(n, 42) rescue $!.class)
  r << (m.const_defined?(n) rescue $!.class)
  r << (eval("defined?(m::#{n})") rescue $!.class)
  r << (m.const_get(n) rescue $!.class)

  p [n.encoding, r]
end
p Module.new.const_set("Àx".encode("iso-8859-15"), 1), (Module.new.const_set("à".encode("iso-8859-15"), 1) rescue $!.class)
