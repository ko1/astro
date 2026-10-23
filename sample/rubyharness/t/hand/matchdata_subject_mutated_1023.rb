# A String changed in place after a match: $~ keeps the text it matched (CRuby's MatchData#string is a frozen
# snapshot).  koruby's MatchData read the live String, so iniparse's `m = /^(\s+).*$/.match(line); line.lstrip!;
# m[1]` gave "[s", and a shortened subject made #post_match read past its end (a hang).
s = +"  [section]"
m = /^(\s+).*$/.match(s)
s.lstrip!
p m[1], m[0], m.string, m.pre_match, m.post_match, m.string.frozen?, s
s3 = +"hello"; s3 =~ /l+/; s3.replace("zz"); p $~[0], $`, $', s3
s4 = +"hello world"; s4 =~ /o w/; s4.upcase!; p $~[0], $~.pre_match; s4.tr!("L", "x"); p $~.string, s4
s7 = +"key = val"; if s7 =~ /=/ then s7.chomp!("val"); p $', $` end
s8 = +"abc def"; s8 =~ /(\w+) (\w+)/; s8.clear; p $1, $2, $~.post_match
s9 = +"a-b-c"; s9 =~ /-(b)-/; s9.squeeze!("-"); s9[0] = "Z"; s9.insert(1, "!"); p $~.captures, $~.offset(1), s9
s10 = +"xyz"; s10 =~ /y/; s10.setbyte(1, 65); s10.succ!; p $~[0], $~.pre_match, s10
