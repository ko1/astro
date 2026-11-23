# =~ は \K の前の、マッチが始まった位置を返す（$~.begin(0) は \K の後）。koruby は begin(0) と同じ値を返していた
p("abc" =~ /b\Kc/, $~.begin(0), $~.pre_match, $~[0])
p(/b\Kc/ =~ "abc", "xabc" =~ /a(b)\Kc/, $~.begin(1), $~[0])
p("aaa" =~ /a\Ka\Ka/, $~.begin(0))            # \K が 2 つ: 最初の始まり
p("abc" =~ /x\K|b\Kc/, "abc" =~ /(?:b\Kx)?c/) # 通らなかった枝の \K は効かない
p("abc".index(/b\Kc/), "abc".match?(/b\Kc/), "abcabc".scan(/b\Kc/), "abc".sub(/b\Kc/, "Z"))
$_ = "zabc"; p(~/b\Kc/)
