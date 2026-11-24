# Array#index / #find_index / #rindex の offset: 付きでブロック無しの Enumerator が offset を引き継ぐ（test_array から、11/24）
a = [nil, 99, "cat", 99, [1, 2, 3]]
p a.index(offset: 2).each { |e| e == 99 }
p a.find_index(offset: 1).each { |e| e == 99 }
p a.rindex(offset: 2).each { |e| e == 99 }
p a.rindex(offset: -1).each { |e| e == 99 }
p a.index(offset: 9).each { |e| e == 99 }
p a.index(offset: 2).size
