# Symbol#to_proc の proc 経由で呼んだ Kernel#eval は、呼んだ側のローカル変数を見る（koruby は Proc#call の C のフレームを呼んだ側と取り違えて NameError）
d = 5
p :send.to_proc.call(self, :eval, "d")
p :send.to_proc.(self, :eval, "d + 1")
p method(:eval).call("d")
p [self].map { |o| o.send(:eval, "d") }
def m(x) = :send.to_proc.call(self, :eval, "x * 2")
p m(21)
p ->(&f) { f[self, :eval, "[d, __LINE__]"] }[&:send]
