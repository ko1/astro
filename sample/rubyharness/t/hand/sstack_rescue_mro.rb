# SystemStackError の rescue は C スタックの底の近くで走る。そこで祖先の並べ直し（MRO）が要るクラス操作をしても落ちない。
# Fiber / Thread の C スタックは 1MiB で、番人のページの下に残るのは 48KB。祖先のバッファ（8KB）をスタックに
# 置くとここで SEGV した。深さ 24 は、バッファが 2KB だった頃でも superclass ごとの再帰で落ちていた形。
# GC STRESS=1（毎 alloc）では 1 通りに 80〜90 秒かかり、make test STRESS=1 の 120 秒では TIMEO になる（間隔 7 は通る）。
module SsMx; end
def ss_rec(k)
  ss_rec(k)
rescue SystemStackError
  o = Object.new
  o.extend(SsMx)                      # MRO のキャッシュを無効にする
  kk = Class.new(k) { include SsMx }
  throw :ss_done, [kk.ancestors.size - Object.ancestors.size, kk.new.is_a?(k), k.include?(SsMx)]
end
main = nil
[0, 24].each do |depth|
  k = Class.new
  depth.times { k = Class.new(k) }
  body = lambda { catch(:ss_done) { ss_rec(k) } }
  p [depth, :fiber, Fiber.new { body.call }.resume]
  p [depth, :thread, Thread.new { body.call }.value]
  main = body
end
p [24, :main, main.call]   # main thread は 1 回だけ（2 回目の SystemStackError は別の不具合: docs/todo.md）
