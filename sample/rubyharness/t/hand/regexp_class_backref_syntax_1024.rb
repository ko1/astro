# Onigmo syntax: a level on a numeric backref (\k<1-0>), an empty side of && (the empty set), and \u{a b} in a class whose last
# codepoint starts a range (regexp_parser specs; astrogre rejected the first two at parse time)
p((/(abc)\k<1-0>/ =~ "abcabc"), (/(abc)\k<1+0>/ =~ "abcabc"), (/(?<n>a)\k<n+0>/ =~ "aa"))
p((/[a&&]/ =~ "a"), (/[&&a]/ =~ "a"), (/[a&&b]/ =~ "a"))
p Regexp.new('[\u{40 42}-ሴ]').match?("؀")
p [(/[&&a]/ =~ "&"), (/[&&a]/ =~ "a"), (/[a&&]/ =~ "a"), (/[a&&]/ =~ "&"), (/[a&&]b/ =~ "ab"), (/[^a&&]/ =~ "a"), (/[a&&&&b]/ =~ "a"), (/[ab&&]/ =~ "b"), (/[&&]/ =~ "&"), (/x[&&a]/ =~ "x")]
p [(/[a-c&&b-d]/ =~ "c"), (/[\u{61 62 63}]/ =~ "b"), (/[\u{30 35}-\u{39}]/ =~ "7"), (/[\u{30 35}-\u{39}]/ =~ "3")]
p((/(?<a>x)\k<a+0>/ =~ "xx"), (/(x)\k<-1+0>/ =~ "xx"), (/(a)(b)\k<-2+0>/ =~ "aba"))
