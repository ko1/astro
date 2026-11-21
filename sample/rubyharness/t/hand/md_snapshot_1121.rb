# MatchData keeps the text it matched, whatever happens to the String afterwards (CRuby: a frozen copy)
line = "   key = value"
m = /^(\s+)(\w+)/.match(line)
line.lstrip!
p m[1], m[2], m.pre_match, m.post_match, m.string, m.string.frozen?, m.begin(2), m.offset(2)
s = "a" * 50 + "XYZ" + "b" * 50          # a String with its own buffer
m2 = /X(Y)Z/.match(s)
s[0, 60] = "-" * 60
p m2[0], m2[1], m2.pre_match.size, m2.post_match.size, m2.string == ("a" * 50 + "XYZ" + "b" * 50)
s2 = +"hello world"
m3 = s2.match(/(o) (w)/)
s2 << " and more"
p m3.string, m3.post_match, m3[2]
s3 = +"Sep 12 2001"
m4 = /(\w+) (\d+)/.match(s3)
s3[0, 6] = " " * 6
p m4[1], m4[2], m4.to_a, m4.captures
x = "abc def"
"zzz" =~ /z/
y = $~
x =~ /(b)c/
t = $~
x.upcase!
p y[0], t[0], t[1], t.pre_match, $~[0]
z = +"foo bar"
z.sub!(/o+/) { "0" }
p $~[0], $~.pre_match, $~.post_match, z
w = +"1,2,3"
w.gsub!(/\d/) { |d| (d.to_i * 2).to_s }
p $~[0], $~.string, w
q = +"slice me"
q.slice!(/ice/)
p $~[0], $~.string, q
md = /b/.match(+"abc"); md2 = md.dup
md.string; p md2[0], md2.pre_match, md == md2, md.hash == md2.hash
b = +"x" * 100
mm = b.match(/x+/)
b.setbyte(0, 65); b.insert(1, "Q"); b.replace("short")
p mm[0].size, mm.string.size, b
p((/(?<k>a)/ =~ (u = +"a"); u.replace("b"); $~[:k]))
fr = "frozen text".freeze
mf = fr.match(/text/)
p mf.string.equal?(fr), mf[0]
ch = "chilled lit"
mc = ch.match(/lit/)
ch << "!" rescue nil
p mc.string, mc.post_match
# not $~ any more: a later match replaced it
l2 = +"   indented line"
m5 = /^(\s+)(\w+)/.match(l2)
"other" =~ /th/
l2.lstrip!
p m5[1], m5[2], m5.pre_match, m5.post_match
big = "a" * 60 + "KEY" + "c" * 60
m6 = /K(E)Y/.match(big)
"x" =~ /x/
big[0, 70] = "#" * 70
p m6[0], m6[1], m6.post_match.size
ms = %w[alpha beta gamma].map { |w| /(a)/.match(w) }
"zz" =~ /z/
ws = ms.map(&:string)
p ms.map { _1[1] }
