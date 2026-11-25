# Regexp.new の構文エラーの文言は Onigmo のもの（`)(` / `(?` / `(?<` / `\g<x>` / `\k<a` / 未知のオプション `(?z)` ほか。test_regexp、11/25）。look-behind の検査と無限再帰の検出はまだ（todo）
pats = [
  '\k<x',
  '\k<x+',
  '()\k<-2>',
  '()\g<-2>',
  '(.\g<2>)',
  '[\40000000000',
  '[\600000000000.',
  ')(',
  '(?<=a|bc)',
  '(?<=\K)',
  '(?<=a\Kb)',
  '\g<x>',
  '(?<x>a)\g<y>',
  '(a)\k<2>',
  '(a)\1\2',
  '(?<n>a)\1',
  'a{1,0}',
  'a{,}',
  '(?',
  '(?<',
  '[a-\d]',
  '[[:foo:]]',
  '(?P<x>a)',
  '\p{',
  '\8',
  '(?i-i:a)',
  '(?~a)',
  '(?(1)a|b)',
  '(a)(?(1)b|c|d)',
  '\X{2}',
  '(?<a-1>)',
  '(?<=\b)',
  '(?<=(?<!a)b)',
  '\c',
  '\M-',
  '\C-',
  '\u{110000}',
  '\u{}',
  '[\u{110000}]',
  '(?a)(?u)',
  '(?<1a>x)',
  '\k<>',
  '\k<a',
  '\g<>',
  '\g<',
  '\k<a b>',
  '\g<a b>',
  '(?<a b>x)',
  '(?<a',
  '(?<a>',
  '(',
  '(a',
  'a)',
  '[a',
  '[',
  '(?z)',
  '(?x',
  '(?<=',
  '(?<!',
  '(?>',
  '(?:',
  '(?#',
  '(?#a',
  '\\',
  'a{',
  'a{1',
  'a{1,',
  '*',
  '+a',
  '?',
  '(?<a>x)\k<b>',
  '(?<a>x)\g<b>',
  '(x)\k<1',
  '(x)\g<2>',
  '(x)\k<2>',
  '(?<a>x)\k<1>',
  '\k<-1>',
  '(x)\k<-2>',
  '\p{x',
  'a{2,1}',
  '[b-a]',
  '[[:alpha:]-z]',
  '(?i',
  '\x',
  '\x{',
  '\x{1',
  '\u',
  '\u{',
  '\u12'
]
pats.each do |s|
  r = begin; Regexp.new(s); "ok"; rescue RegexpError => e; e.message.sub(/: \/.*/m, "")[0, 80]; rescue Exception => e; e.class.to_s; end
  puts "#{s.inspect}: #{r}"
end
# 文字クラス: 先頭の `]` は文字、後ろに `]` が 1 つも無ければ empty char-class
['[', '[]', '[]]', '[^]', '[a', '[]a', '[^]]', '[]-a', '[]]]', '[]a]', '[^]a', '[a]', '[]\]', '[]a\]', '[^]\]', '[]\x5d'].each do |s|
  r = begin; Regexp.new(s); "ok"; rescue RegexpError => e; e.message.sub(/: \/.*/m, ""); end
  puts "#{s.inspect}: #{r}"
end

# 符号つきの名前・相対番号の呼び出し（監査 11/25）
[
  '(a\g<+x>)',
  '(a\g<-x>)',
  '(a\g<+1>)',
  '(a)\g<+1>',
  '(a\k<+x>)',
  '(a\k<-x>)',
  '(?<x>a)\k<+x>',
  '(?<x>a)\k<x+0>',
  '(a\g<+>)',
  '(a\g<x+1>)',
  '\g<+0>',
  '\g<-0>',
  '(a)\g<-2>',
  '(a)\g<-1>'
].each do |s|
  r = begin; Regexp.new(s); "ok"; rescue RegexpError => e; e.message.sub(/: \/.*/m, ""); end
  puts "#{s.inspect}: #{r}"
end
# 名前付きグループがあると `\g<+x>`（`+` は相対番号の印）は番号の呼び出しとして拒否される（監査 11/25）
['(?<x>a)\g<+x>', '(?<x>a)(b\g<+x>)', '(?<x>a)\g<x>', '(a\g<+x>)', '(?<x>a)\g<+1>'].each do |s|
  r = begin; Regexp.new(s); "ok"; rescue RegexpError => e; e.message.sub(/: \/.*/m, ""); end
  puts "#{s.inspect}: #{r}"
end
