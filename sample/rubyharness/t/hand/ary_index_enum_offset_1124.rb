# Array#index / #find_index / #rindex の offset: 付きでブロック無しの Enumerator が offset を引き継ぐ（test_array から、11/24）
a = [nil, 99, "cat", 99, [1, 2, 3]]
p a.index(offset: 2).each { |e| e == 99 }
p a.find_index(offset: 1).each { |e| e == 99 }
p a.rindex(offset: 2).each { |e| e == 99 }
p a.rindex(offset: -1).each { |e| e == 99 }
p a.index(offset: 9).each { |e| e == 99 }
p a.index(offset: 2).size
# 型検査は Enumerator を回すときまで（ブロックも位置引数も無いと RETURN_ENUMERATOR が先、監査 11/25）
def t(l) = (begin; r = yield; p [l, r.is_a?(Enumerator) ? r.inspect : r]; rescue Exception => e; p [l, e.class, e.message]; end)
t(:fi_str) { [1, 2, 3].find_index(offset: "x") }
t(:ri_str) { [1, 2, 3].rindex(offset: "x") }
t(:fi_unknown) { [1, 2, 3].find_index(foo: 1) }
t(:ri_unknown) { [1, 2, 3].rindex(foo: 1) }
t(:fi_blk) { [1, 2, 3].find_index(offset: "x") { true } }
t(:ri_blk) { [1, 2, 3].rindex(offset: "x") { true } }
t(:fi_pos) { [1, 2, 3].find_index(2, offset: "x") }
t(:fi_each) { [1, 2, 3].find_index(offset: "x").each { |v| v == 3 } }
t(:fi_neg) { x = [1, 2, 3].find_index(offset: -10); [x.class, x.to_a] }
