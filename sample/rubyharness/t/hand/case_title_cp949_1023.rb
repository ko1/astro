# CP949 / CP936 / CP950 / PCK / MacJapanese are multi-byte (the single-byte guess went by name prefixes and missed them);
# Symbol#upcase & co. check their options like String's and keep the name's encoding; capitalize starts with the
# titlecase form (ǳ → ǲ, Georgian Mtavruli → Mkhedruli, ŉ → ʼN) and swapcase splits a titlecase character (ǲ → dZ).
def t = ((yield; :ok) rescue $!.class)
%w[CP949 CP936 CP950 PCK MacJapanese].each do |e|
  s = "\xa1\xa1\xa1\xa1".b.force_encoding(e)
  p [e, s.size, s.chop.bytesize, s.ord, s.chars.size]
end
p 0xa1a1.chr("cp949") == "\xa1\xa1".b.force_encoding("cp949")
p [t { :a.upcase :fold }, t { :a.swapcase :fold }, t { :a.downcase :fold }, t { :a.upcase :invalid }, t { :a.upcase :turkic, :ascii }, t { :a.downcase :fold, :fold }]
p :ǳ.capitalize, :"ǲx".swapcase, :abc.upcase(:ascii), :"ı".upcase(:turkic), :"çé".upcase.encoding
p ['ǳ'.capitalize, 'Ǳ'.capitalize, 'ǲ'.swapcase, 'ǅ'.swapcase, 'ǈ'.swapcase, "ᲐᲑᲒ".capitalize, "აბ".capitalize, 'ŉx'.capitalize]
p ['ǳa'.capitalize, 'ᾈ'.swapcase, 'ᾀ'.capitalize, 'ß'.capitalize, 'ﬁx'.capitalize, 'ǲ'.capitalize(:ascii), "ǳ".dup.capitalize!, "ǲ".dup.capitalize!]
