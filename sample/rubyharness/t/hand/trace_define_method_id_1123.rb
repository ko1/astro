# define_method で作ったメソッドの本体（とその中の入れ子のブロック）の TracePoint の method_id / defined_class はそのメソッドのもの
# （koruby は本体のブロックを書いた所 = クラス本体から引いて nil だった）。外から渡したブロックは、中で呼んでも書いた所のもの
class KzDM
  def plain(x) = x + 1
  define_method(:bm) { |x = 1| [x].map { |y| plain(y) } }
  define_method(:yi) { |&b| b.call }
  define_method(:empty) { }
end
def tr(*evs)
  out = []
  tp = TracePoint.new(*evs) { |t| out << [t.event, t.method_id, t.defined_class, t.lineno] if t.path == __FILE__ }
  tp.enable { yield }
  out
end
o = KzDM.new
tr(:b_call, :b_return, :line, :call, :return) { o.bm(3) }.each { p _1 }
puts "--"
tr(:b_call, :b_return, :line) { o.yi { 1 + 1 } }.each { p _1 }
puts "--"
p tr(:b_call, :b_return) { o.empty }
