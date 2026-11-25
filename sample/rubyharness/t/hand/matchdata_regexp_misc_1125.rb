# Regexp.union の source は inner の / をエスケープしない・MatchData.new / .allocate は未定義・同じ内容の MatchData は Hash の key として引ける（test_regexp の test_union / test_uninitialized / test_matchdata、11/25）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message[0, 90]]; end)
re = Regexp.union(/\//, "")
t(1) { [re.to_s, re.source, re.inspect] }
t(2) { r2 = eval(re.inspect); [r2.to_s == re.to_s, r2.source == re.source, r2 == re] }
t(3) { [Regexp.union("/", "a").inspect, Regexp.union("/").source, Regexp.union(/a\/b/).inspect, Regexp.new("a/b").inspect, Regexp.new("a/b").source, Regexp.new("a\\/b").source, /a\/b/.source, %r{a/b}.source, %r{a/b}.inspect] }
t(4) { MatchData.respond_to?(:allocate) }
t(5) { MatchData.allocate }
t(6) { MatchData.new }
a = "haystack".match(/hay/); b = "haystack".match(/hay/); c = "haystack".match(/hay(s)?/)
t(7) { [a == b, a.eql?(b), a.hash == b.hash, a == c, a.eql?(c), a.equal?(b)] }
t(8) { h = {a => 42}; [h[b], h[c]] }
t(9) { ["haystack".match(/hay/, 0) == "haystack".match(/hay/, 0), "haystack".match(/a/) == "haystack".match(/a/, 2), "xhay".match(/hay/) == "hay".match(/hay/)] }
t(:dup_clone) { ["ab".match(/a/).dup == "ab".match(/a/), "ab".match(/a/).clone.eql?("ab".match(/a/))] }
t(:subclass) { class MD2 < MatchData; end; [MD2.respond_to?(:new), (MD2.allocate rescue $!.class)] }
t(:union_more) { [Regexp.union("a/b", /c\/d/).source, Regexp.union(/a/i, /b\//m).source, Regexp.union(%r{/}).inspect, Regexp.union("a/b").source] }
