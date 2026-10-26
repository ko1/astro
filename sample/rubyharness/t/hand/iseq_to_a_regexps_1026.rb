class A
  def m(x) = x =~ /ab+c/i && x.sub(/z/n, "")
  def n = [1].map { |y| y.to_s[/\d+/] }
  def self.s = /s#{1}x/
end
def iseq_res(o) = case o
  in Array then o.flat_map { iseq_res(_1) }.uniq
  in Regexp then [o]
  else []
end
%i[m n].each { |k| p [k, iseq_res(RubyVM::InstructionSequence.of(A.instance_method(k)).to_a)] }
p iseq_res(RubyVM::InstructionSequence.of(A.method(:s)).to_a)
