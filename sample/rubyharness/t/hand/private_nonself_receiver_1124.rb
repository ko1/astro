# private はレシーバを字面の self で書いたときだけ（recv = self; recv.m / o.foo = 1 / o[0] = 1 / (self).m は NoMethodError。ふつうの send・属性代入・[] / []= の inline cache の nonself の印）（test_assignment / test_method / test_module、Bug #11096、11/24）
o = Object.new
class << o
  private
  def foo = 42
  def [](i) = 42
  def foo=(a); 42; end
  def []=(i, a); 42; end
end
def try = (yield rescue $!.class)
p try { o.instance_eval { o.foo = 1 } }
p try { o.instance_eval { self.foo = 1 } }
p try { o.instance_eval { o[0] = 1 } }
p try { o.instance_eval { self[0] = 1 } }
p try { o.instance_eval { o[0] } }
p try { o.instance_eval { self[0] } }
p try { o.instance_eval { o.foo } }
p try { o.instance_eval { self.foo } }
p try { o.instance_eval { (self).foo } }
p try { o.instance_eval { foo } }
p try { o.instance_eval { self.foo += 1 } }
p try { o.instance_eval { self[0] += 1 } }
p try { o.instance_eval { x = o; x.foo = 1 } }
p try { o.instance_eval { o["k"] } }
recv = self
p try { recv.include }
p try { recv.define_method }
class C
  def pub = (q = self; [try { q.pr }, try { self.pr }, try { pr }])
  private def pr = :pr
  protected def pt = :pt
  def via(o) = [try { o.pt }, try { self.pt }]
end
p C.new.pub, C.new.via(C.new)
