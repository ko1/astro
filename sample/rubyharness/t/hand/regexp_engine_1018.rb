# astrogre vs Onigmo: \R with U+0085/2028/2029, an empty iteration satisfies the rest of {m,n}, \A{0,1} is not anchored,
# \k<name> over duplicate names, /i backrefs fold per character, repeat range limit, unterminated (?#, three-branch conditional.
[/^(?:a*){3,5}$/, /^(?:a*){3}$/, /^(?:a*){2,3}$/, /^(?:a*){1,2}$/, /^(?:a*){0,2}$/, /^(?:a*){2}$/, /^(?:a*){2,}$/, /^(a*){2,3}$/, /(?:a*){3,5}/, /^(?:a?){3,5}$/, /^(?:b|a*){3,5}$/].each { |r| print r.inspect, " ", (r =~ "").inspect, " ", (r =~ "aa").inspect, "\n" }
[[/\A{0,1}a/, "____abc"], [/\A?a/, "__a"], [/\A*a/, "__a"], [/^?a/, "__a"], [/\b?a/, "ba"], [/\A{2}a/, "a"], [/a\z?b/, "ab"], [/(?=x)?a/, "a"]].each { |r, s| p [r, (r =~ s)] }
[[/\A(?<x>.)(?<x>.)\k<x>\z/, "abb"], [/\A(?<x>.)(?<x>.)\k<x>\z/, "aba"], [/\A(?<x>.)(?<x>.)\k<x>\z/, "abc"], [/(?<x>a)|(?<x>b)\k<x>/, "bb"], [/\A(?:(?<x>a)|(?<x>b))\k<x>\z/, "aa"], [/\A(?:(?<x>a)|(?<x>b))\k<x>\z/, "ab"]].each { |r, s| m = r.match(s); p [r, s, m && m.to_a] }
p(/\A\R\z/ =~ "\u0085", /\A\R\z/ =~ " ", /\A\R\z/ =~ "\r\n", /\A\R\R\z/ =~ "\n\r")
p(/^(Ａ)(a)\1\2$/i =~ "ＡAａa", /(é)\1/i =~ "éÉ", /(k)\1/i =~ "kK", /(k)\1/i =~ "kK", /(ab)\1/i =~ "abAB", /(a)\1/i =~ "ab")
["a{100001}", "a{3,100001}", "a{100000}", "(?#", "((?(1)x|x|)x)+"].each { |s| p((Regexp.new(s).source rescue $!.class)) }
