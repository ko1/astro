# Struct.new / Data.define の作ったクラスでも superclass.inherited が呼ばれる（rb_class_inherited。members は済み・ブロックより前）。inherited_spec（11/24）
a = Class.new(Struct) { def self.inherited(k) = (p [:inh, k.superclass.equal?(self), (k.members rescue :nomem)]; super) }
b = a.new(:member) { p [:blk] }
d = Class.new(Data) { def self.inherited(k) = (p [:inhd, k.superclass.equal?(self)]; super) }
e = d.define(:x)
class Struct; def self.inherited(k) = (p [:struct_inh]; super); end
S = Struct.new(:q)
p S.members, b.members, e.members
