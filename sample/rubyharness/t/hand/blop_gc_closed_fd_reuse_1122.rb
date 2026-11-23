# GC が閉じた IO の fd 番号を、次の pipe が使い回す。epoll の engine は、閉じた番号を「登録済み」と覚えたままにして
# 新しい pipe を登録せず、その待ちが永久に起きなかった（GC の close が engine の記録を消していなかった）
def t(tag) = (puts "#{tag}: #{(yield).inspect}" rescue puts("#{tag}: #{$!.class}: #{$!.message[0, 60]}"))
def park_and_drop
  a, b = IO.pipe
  a.timeout = 0.01
  (a.read(1) rescue nil)                 # 待って期限切れ: epoll には有効なまま残る
end
t(:reuse_after_gc) do
  park_and_drop
  GC.start; GC.start                     # a, b は捨てられて、GC が fd を閉じる
  c, d = IO.pipe
  th = Thread.new { c.read(2) }
  Thread.pass
  d.write("ok")
  th.value                               # 番号を使い回したかは GC の時機しだいなので出さない
end
