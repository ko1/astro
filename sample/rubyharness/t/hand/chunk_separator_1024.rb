# Enumerable#chunk drops elements whose key is nil / :_separator and keeps :_alone ones alone, for Array / Range /
# Enumerator too (koruby had C versions that grouped them; ruby-git parses `git worktree list` with it)
s = "a\nb\n\nc\n\n\nd\n"
p s.each_line(chomp: true).chunk { |l| l.empty? ? :_separator : true }.map { |_, ls| ls }
p [1, 2, nil, 3].chunk { |x| x.nil? ? :_separator : true }.to_a
p [1, 2, 3, 4].chunk { |x| x.even? ? :_alone : true }.to_a
p [1, 2, 3].chunk { |x| x == 2 ? nil : true }.to_a
p (1..6).chunk { |x| x % 3 == 0 ? :_separator : x.odd? }.to_a
p [1,2].each.chunk { |x| :_separator }.to_a
begin; [1].chunk { :_foo }.to_a; rescue => e; p [e.class, e.message]; end
p({a: 1, b: 2, c: 3}.chunk { |k, v| v.odd? }.to_a)
e = [3, 1, 4].chunk { _1.odd? }
p e.class, e.size, e.next
p [1, 2].chunk.class
p [1, 1, 2].each.chunk { _1 }.to_a
