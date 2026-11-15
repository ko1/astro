require 'cgi/escape'

# CGI.escapeHTML: the String / ASCII-compatible case koruby answers in one C call, and the arguments it converts first
class MyStr < String; end
conv = Object.new
def conv.to_str = "a<b>&\"'"
bad = Object.new
def bad.to_str = 1
args = [
  "plain", "", "a<b>&\"'c", "<<>>", "&amp;", "日本語<p>", "café & co".encode("ISO-8859-1"), "bin\xff<".b,
  "broken\xff<".dup.force_encoding("UTF-8"), "sjis<".encode("Shift_JIS"), "<utf16>".encode("UTF-16LE"), "<utf32>".encode("UTF-32BE"),
  "frozen<".freeze, MyStr.new("sub<class>"), conv, bad, nil, 1, :sym, ["a"],
]
args.each do |a|
  r = begin
    s = CGI.escapeHTML(a)
    [s, s.encoding, s.frozen?, s.equal?(a), s.class == String]
  rescue => e
    [e.class, e.message]
  end
  p r
end
p CGI.escape_html("<x>"), CGI.h("<y>")
o = Object.new
o.extend(CGI::Escape)
p o.escapeHTML("<z>&"), (o.escapeHTML(nil) rescue [$!.class, $!.message])
p((CGI.escapeHTML rescue [$!.class, $!.message]))
p((CGI.escapeHTML("a", "b") rescue [$!.class, $!.message]))
s = +"keep<"
t = CGI.escapeHTML(s)
t << "!"
p [s, t]
