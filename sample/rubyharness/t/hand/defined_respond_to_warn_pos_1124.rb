# defined?(recv.m) が聞く 1 引数の #respond_to? の非推奨の警告に file:line が付く（メソッド・ブロックの中も、11/24）
$VERBOSE = true; Warning[:deprecated] = true
def Warning.warn(m, **) = $stdout.print(m)   # 出力の順を揃える
class X; def respond_to?(n); true; end; end
def m(o)
  defined?(o.foo)
end
p m(X.new)
[1].each { |i| p defined?(X.new.bar) }
pr = proc { defined?(X.new.baz) }
p pr.call
p defined?(X.new.qux(1, 2))
