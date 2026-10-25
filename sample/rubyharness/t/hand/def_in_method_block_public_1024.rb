# A def in a block inside a method body: public on Object (top level) / public in the class, as directly in the method (2026-10-24).
def m1 = [1].each { def in_blk = :p }
m1
p Object.public_method_defined?(:in_blk), Object.private_method_defined?(:in_blk)
def m2 = [1].each { [2].each { def in_blk2 = :p } }
m2
p Object.public_method_defined?(:in_blk2)
[1].each { def top_blk = :t }
p Object.private_method_defined?(:top_blk)
class C
  private
  def m3 = [1].each { def c_blk = :c }
end
C.new.send(:m3)
p C.public_method_defined?(:c_blk)
pr = proc { def via_proc = :v }
def m4(pr) = pr.call
m4(pr)
p Object.private_method_defined?(:via_proc)
def m5 = -> { def in_lambda = :l }.call
m5
p Object.public_method_defined?(:in_lambda)
