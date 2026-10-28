# ai4r / actionmailer (2026-10-28, v): @@x in a block written in a class body is the body's class, not the block's self —
# Class.new / instance_exec blocks, and the defs (instance and singleton) inside them, all meet at the same @@x
class KzCvB1
  S = Class.new do
    @@inst = []
    def self.inst = @@inst
    def initialize; @@inst << 1; end
  end
end
KzCvB1::S.new
p KzCvB1::S.inst, KzCvB1.class_variables, KzCvB1::S.class_variables
class KzCvB2
  @@flag = :b2
  def self.cb(&b) = (@cb = b)
  def self.run(o) = o.instance_exec(&@cb)
  cb { @@flag }
end
class KzCvRunner; def go = KzCvB2.run(Object.new); end
p KzCvRunner.new.go
module KzCvM3
  class KzCvC3
    @@v = 3
    B = proc { @@v }
  end
end
p Object.new.instance_exec(&KzCvM3::KzCvC3::B), KzCvM3::KzCvC3::B.call
class KzCvB4
  def self.mk = Class.new { def self.r = (@@w rescue :none) }
  @@w = 4
end
p KzCvB4.mk.r
