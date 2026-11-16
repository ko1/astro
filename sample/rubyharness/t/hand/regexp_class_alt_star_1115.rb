# `(?:C|R)*` with C one character class: the match, the captures and the backtracking order stay the same
def m(re, s)
  md = re.match(s)
  md ? [md.begin(0), md[0], md.captures, md.pre_match.size, md.post_match] : nil
end

subjects = [
  "", "a", "\"\"", "\"abc\"", "\"a\\nb\"", "\"a\\\"b\" tail", "\"\\u00e9x\\u12\"", "\"unterminated", "\"a\\qb\"",
  "abcabc", "aaab", "aaa", "abab-abab", "xyz", "a,b,,c", "aXbXc", "aaXaa!", "foo bar  baz", "a.b.c.", "ab\ncd",
  "1,22,333;4", "--a--b", "\\\\", "\\", "a\\", "\\a", "日本語", "日本\\語\"", "aé\\néb", "\"é\\\"\"", "a" * 40 + "\\n" + "b" * 40,
]
patterns = [
  /"((?:[^\x0-\x1f"\\]|\\["\\\/bfnrt]|\\u[0-9a-fA-F]{4})*)"/,
  /"((?:[^\x0-\x1f"\\]|\\["\\\/bfnrt]|\\u[0-9a-fA-F]{4}|\\[\x20-\x21\x23-\x2e\x30-\x5b\x5d-\x61\x63-\x65\x67-\x6d\x6f-\x71\x73\x75-\xff])*)"/n,
  /"(?:[^"\\]|\\.)*"/, /"(?:[^"\\]|\\.)*/, /(?:[^"\\]|\\.)*"/, /\A(?:[^"\\]|\\.)*\z/, /(?:[^"\\]|\\.)*x/,
  /(?:[a-c]|ab)*c/, /(?:[a-c]|ab)*b/, /(?:a|ab)*c/, /(?:[ab]|abc)*c/, /(?:[ab]|abc)*$/, /\A(?:[ab]|abab-)*\z/,
  /(?:[a-z]|X(?=a))*!/, /(?:[a-z]|X)*a/, /(?:[a-z]|X)*aa/, /(?:[a-z]|X[a-z])*X/, /(?:[^,]|,,)*/, /(?:[^,]|,(?!,))*/,
  /(?:[a-z]|(X))*/, /(?:[a-z]|(X)|(!))*/, /((?:[a-z]|X)*)(a+)/, /((?:[a-z]|X)*?)(a+)/, /(?:[a-z]|X)*+a/, /(?>(?:[a-z]|X)*)!/,
  /(?:[a-z]|(X))*\1/, /(?:[a-z]|(?<x>X))*\k<x>?c/, /(?:(?:[a-z])|X)*c/, /(?:(?:[a-z]|Y)|X)*c/, /(?:[a-z]|X|Y)*c/,
  /(?:[a-z]|X)+c/, /(?:[a-z]|X){0,}c/, /(?:[a-z]|X){2,}c/, /(?:[a-z]|X)*?c/, /(?:[a-z]|X)?c/, /(?:[a-z]|X){0,3}c/,
  /(?:[a-z]|)*c/, /(?:[a-z]|X?)*c/, /(?:[a-z]|X*)*c/, /(?:[a-z]|\b)*c/, /(?:[a-z]|(?:))*X/, /(?:[a-z]|()X)*\1c/,
  /(?:\w|\s\s)*/, /(?:\w|\s)*z/, /(?:\d|,\d)*;/, /(?:[^-]|--)*b/, /(?:[^-]|-)*b/, /(?:.|\n)*d/, /(?:[^\n]|\n)*c/,
  /(?:[ab]|[bc]c)*c/, /(?:[ab]|bc)*bc/, /(?:[ab]|a)*ab/, /(?:[ab]|.)*b\z/,
  /(?:[^\\]|\\.)*/, /(?:[^\\]|\\\\)*\z/, /(?:[^\\]|\\[a-z])*\\/, /\A(?:[^\\]|\\.)*\z/m,
  /(?:[^"\\]|\\.)*/i, /(?:[A-Z]|x)*c/i, /(?:[^é]|éb)*b/, /(?:[日本]|語)*/, /(?:[^語]|語")*/, /(?:\p{Alpha}|\\.)*/, /(?:[[:alpha:]]|\\n)*b/,
  /(?:[a-z]|X)*(?:[a-z]|X)*c/, /((?:[a-z]|X)*)*c/, /(?:(?:[a-z]|X)*|Y)*c/, /(?:[a-z]|X)*(?<!a)c/, /(?<=a)(?:[a-z]|X)*c/,
  /(?<q>(?:[a-z]|X\g<q>?Y)*)!/, /(?:[a-z]|X(?:[a-z]|Y)*X)*c/, /(?:[a-z]|X)*\Gc/, /(?:[a-z]|X)*\Kc/, /(?~X)(?:[a-z]|X)*c/,
]
require "strscan"
def sc(re, s, pos)
  ss = StringScanner.new(s)
  ss.pos = pos if pos <= s.bytesize
  r = ss.scan(re)
  [r, ss.pos, ss[1], ss[2], ss.matched_size]
end
patterns.each do |re|
  are = Regexp.new("\\A(?:" + re.source + ")", re.options)   # one start position: the form the rewrite applies to
  subjects.each do |s|
    r = begin; m(re, s); rescue => e; e.class; end
    rb = begin; m(re, s.b); rescue => e; e.class; end
    ra = begin; m(are, s); rescue => e; e.class; end
    rab = begin; m(are, s.b); rescue => e; e.class; end
    scan_ok = !re.source.include?("(?<=") && !re.source.include?("\\K")   # koruby's scanner differs there with a plain class too
    s0 = begin; scan_ok ? sc(re, s, 0) : [nil]; rescue => e; e.class; end
    s1 = begin; scan_ok ? sc(re, s.b, 1) : [nil]; rescue => e; e.class; end
    p [re.source[0, 24], s[0, 14], r, rb, ra, rab, s0, s1] if r || rb || ra || rab || s0[0] || s1[0]
  end
end

# every match, replacement and split through the same shape
s = %q{say "a\"b", "c" and "d\\\\" then "Ax" end "}
p s.scan(/"(?:[^"\\]|\\.)*"/), s.scan(/"((?:[^"\\]|\\.)*)"/), s.gsub(/(?:[^"\\]|\\.)*"/) { |x| x.size.to_s }, s.split(/"(?:[^"\\]|\\.)*"/)
p s.b.scan(/"(?:[^"\\]|\\.)*"/n).map(&:size), s =~ /(?:[^"\\]|\\.)*\z/, $~[0].size, s.index(/(?:[a-z]|\\.)*\\\\/), s.rindex(/(?:[a-z]|X)*d/)

# a long run does not overflow, and backing off through it still finds the earlier exit
long = "a" * 100_000
p (/\A"(?:[^"\\]|\\.)*"/ =~ "\"" + long + "\""), $~[0].size, (/\A(?:[a-z]|X)*b/ =~ long), (/\A(?:[a-z]|X)*a\z/ =~ long), $~.end(0)
p (/\A(?:[a-z]|Xa)*Xb/ =~ ("ab" * 2000 + "Xa" * 2000 + "Xb")), $~.end(0), (/\A(?:[^\\]|\\.)*\\/ =~ long + "\\" + long), $~.end(0)
short = "a" * 2000
p (/"(?:[^"\\]|\\.)*"/ =~ "\"" + short + "\""), $~[0].size, (/(?:[a-z]|X)*b/ =~ short), (/(?:[a-z]|X)*a\z/ =~ short), $~.end(0)

require "strscan"
sc = StringScanner.new(long + "\\n" + long + "\"")
p sc.scan(/(?:[^"\\]|\\.)*"/).size, sc.eos?, sc.reset.scan(/(?:[^"\\]|\\.)*!/), sc.scan(/(?:[a-z]|\\n)*/).size, sc.scan(/(?:[a-z]|\\n)*b/), sc.pos
sc = StringScanner.new(%q{"key": "va\"lue", "k2":"x"}.b)
p sc.scan(/"((?:[^\x0-\x1f"\\]|\\["\\\/bfnrt])*)"/n), sc[1], sc.skip(/\s*:\s*/), sc.scan(/"((?:[^\x0-\x1f"\\]|\\["\\\/bfnrt])*)"/n), sc[1], sc.pos
