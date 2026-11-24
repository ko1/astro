# Array#index / #find_index / #rindex の offset:（Feature #17056、CRuby 4.1）: index は開始位置（負は末尾から）、rindex は正なら下限・負なら末尾からの開始位置、範囲外は nil、引数とブロックの両方なら警告、未知のキーワードは ArgumentError（11/24）
a = [1, 2, 1, 2]
p a.index(1, offset: 1), a.find_index(2, offset: -2), a.index(1, offset: 4), a.index(1, offset: -5), a.index(9, offset: 0)
p a.rindex(1, offset: 1), a.rindex(1, offset: 3), a.rindex(2, offset: -2), a.rindex(1, offset: 4), a.rindex(1, offset: -5)
p a.index(offset: 2) { |x| x == 1 }, a.rindex(offset: 1) { |x| x == 1 }, a.rindex(offset: -3) { |x| x == 2 }
o = Object.new; def o.to_int = 1
p a.index(2, offset: o)
p((a.index(1, offset: "x") rescue [$!.class, $!.message]))
p((a.index(1, foo: 1) rescue [$!.class, $!.message]))
p a.index(offset: 1).class, a.index(1), a.rindex(2), a.index { |x| x == 2 }
