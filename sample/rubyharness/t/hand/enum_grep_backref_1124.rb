# Enumerable#grep / grep_v のブロックの $1 / $~ はその照合のもの（呼び出し元の $~）、ブロック無しの Regexp は $~ を変えない（test_enum の test_ruby_svar、11/24）
k = Class.new { include Enumerable; def each = %w(bar baz).each { |e| yield e } }
svars = []; k.new.grep(/(b.)/) { svars << $1 }; p svars, $~
svars = []; k.new.grep_v(/(x.)/) { svars << $~ }; p svars, $~
svars = []; %w(bar baz).grep(/(b.)/) { svars << $1 }; p svars
svars = []; %w(bar baz).each_slice(1).grep(/x/) { svars << $~ }; p svars
p k.new.grep(/z/), $~
def m(k) = (k.new.grep(/(a)r/) { $1 }; $~)
p m(k)
p (1..10).grep(2..4), [:a, "b", 1].grep(String), %w(a b).grep(/a/) { _1.upcase }, ["a", 1].grep_v(Integer), {a: 1}.grep(Array)
o = BasicObject.new; def o.===(x) = x == 1; p [1,2].grep(o), [1,2].grep_v(o)
