# more than 256 capture groups (Onigmo allows 32767): the match result, $~, sub/gsub/scan/partition/split, lookarounds,
# \g<> and UTF-16 all see every group
[255, 256, 300, 32767, 32768].each do |n|
  re = Regexp.new("(a)" * n)
  m = re.match("a" * n)
  p [n, m && m.size, m && m[n], m && m.begin(n - 1), m && m.offset(n)]
rescue => e
  p [n, e.class, e.message[0, 60]]
end
re = Regexp.new("(a)" * 299 + "(b)?")
p ("a" * 299) =~ re, $~[300], $~.captures.size, $~.to_a.compact.size
p ("a" * 300).sub(Regexp.new("(a)" * 300), '\9-\+'), $1
p ("a"*300 + "-" + "a"*300).gsub(Regexp.new("(a)" * 300)) { $~[300] + $~.begin(299).to_s }
p ("a"*600).scan(Regexp.new("(a)" * 300)).map(&:size)
p ("xx" + "a"*300).partition(Regexp.new("(a)" * 300)).map(&:size)
p ("a"*300).match?(Regexp.new("(?=" + "(a)" * 300 + ")" + "(?!" + "(b)" * 300 + ")a"))
p ("a"*300 + "b").rindex(Regexp.new("(a)" * 300))
p ("a"*300).byteindex(Regexp.new("(a)" * 300)), ("a"*300).split(Regexp.new("(a)"*300)).size
p Regexp.new("(?<x>a)" + "(b)" * 299).match("a" + "b" * 299)[:x]
re3 = Regexp.new("(?<n>(a)" + "(a)"*300 + ")\\g<n>?")
p ("a"*602).match(re3)&.size
p ("a"*300).encode("UTF-16LE").match(Regexp.new(("(a)" * 300).encode("UTF-16LE")))&.size
