# 深い入れ子の Array / Hash 同士の == / eql? は C の再帰が深くなると SystemStackError（SEGV しない。test_exception の test_stackoverflow_by_funcall、11/24）
def t
  yield
rescue SystemStackError => e
  e.class
end
a, b = [], []
100_000.times { a, b = [a], [b] }
p t { a == b }
p t { a.eql?(b) }
h1, h2 = {}, {}
100_000.times { h1, h2 = {k: h1}, {k: h2} }
p t { h1 == h2 }
x, y = [], []
100.times { x, y = [x], [y] }
p x == y, x.eql?(y)
