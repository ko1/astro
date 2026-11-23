# 1 引数の #respond_to? を C のメソッドの変換が尋ねたとき: 「respond_to? is defined here」も category: :deprecated で
# Warning.warn に渡るので、既定の Warning.warn では Warning[:deprecated] が偽なら何も出ない（11/22 の koruby はこの行だけを出していた）
require "stringio"
class KzR1; def respond_to?(m) = super; def to_ary = [1]; end
def run
  $stderr = StringIO.new
  [].concat(KzR1.new)
  $stderr.string.lines.map { _1.sub(/\A.*?warning: /, "") }
ensure
  $stderr = STDERR
end
$VERBOSE = true
p run
Warning[:deprecated] = true
p run.last
